#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include "fi_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#ifdef RG64_TEST_HD_HOOK
static unsigned hd_hook_calls;
void gx_hd_logo_mark(int bit,int on){(void)bit;(void)on;hd_hook_calls++;}
#endif
#define BASE 0x80000000u
#define BYTES (4u<<20)
#define FB (BASE+0x10000u)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FI isolation:%d %s\n",__LINE__,#x);goto done;}}while(0)
static int task(void){
    if(!oot_gpu_live_begin_task())return 0;
    gx_hr_pass_begin();
    return !gx_render(BASE,NULL)&&!gx.nBad&&oot_gpu_live_end_task();
}
static int matches(const unsigned char *p,unsigned split){
    for(unsigned y=0;y<240;y++)for(unsigned x=0;x<320;x++,p+=4)
        if(p[0]!=(x<split?255:0)||p[1]!=(x<split?0:255)||p[2]||p[3]!=255)return 0;
    return 1;
}
static int dump(const unsigned char *p,unsigned step){
    const char *dir=getenv("RG64_FI_TEST_DUMP");
    if(!dir||!*dir)return 1;
    char path[4096];
    int n=snprintf(path,sizeof path,"%s/fi-%u.rgba",dir,step);
    if(n<0||(size_t)n>=sizeof path)return 0;
    FILE *f=fopen(path,"wb");if(!f)return 0;
    size_t size=320u*240u*4u;
    size_t bytes=fwrite(p,1,size,f);
    return fclose(f)==0&&bytes==size;
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;
    const char *setting=getenv("RGDS_NATIVE_FI_DIRECT_SLOT");int direct=setting&&!strcmp(setting,"1");
    rg64_fi_packet *p=calloc(1,sizeof *p);
    unsigned char *pixels=malloc(320*240*4);
    void *ram=mmap((void*)(uintptr_t)BASE,BYTES,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(p&&pixels&&ram==(void*)(uintptr_t)BASE);
    uint32_t dl[]={0xff10013fu,FB,0xef300000u,0,0xf7000000u,0x07c107c1u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(ram,dl,sizeof dl);memset((void*)(uintptr_t)FB,0x5a,320*240*2);
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    gx_ram_end=BASE+BYTES;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_rdp_init();
    CHECK(task());
    uint32_t canonical=0,addr=0,extra=0;uint64_t gen,epoch;
    CHECK(oot_gpu_live_completed_color(FB,&canonical,&gen,&epoch)&&epoch==1);
    /* Change canonical fill to red. The FI packet changes only the
     * rectangle extent, so the right half remains previous green. */
    dl[5]=0xf801f801u;memcpy(ram,dl,sizeof dl);
    p->magic=RG64_FI_MAGIC;p->version=RG64_FI_VERSION;p->dl=BASE;p->end=BASE+BYTES;
    p->commands=1;p->command[0].addr=BASE+24;
    CHECK(!mprotect(ram,BYTES,PROT_READ));
    CHECK(rg64_read_color_rgba(r,canonical,pixels,320*240*4));
    CHECK(matches(pixels,0)&&dump(pixels,0));
    for(unsigned step=1;step<=2;step++){
        /* Rounded x extent at 1/3 and 2/3 of the 320-pixel motion. */
        const unsigned split=(320u*step+1)/3;
        p->step=step;
        p->command[0].words[0]=0xf6000000u|(((split-1)*4)<<12)|956u;
        CHECK(oot_fi_bind(p,BASE,BASE+BYTES));
        int result=oot_gpu_live_intermediate_slot(BASE,&extra,&addr,direct?FB:0);oot_fi_replay_close();
        CHECK(result==1&&addr==FB&&extra&&extra!=canonical);
        uint32_t same;uint64_t g,t;
        CHECK(oot_gpu_live_completed_color(FB,&same,&g,&t)&&same==canonical&&g==gen&&t==epoch);
        CHECK(rg64_read_color_rgba(r,extra,pixels,320*240*4));
        CHECK(matches(pixels,split)&&dump(pixels,step));
        CHECK(rg64_read_color_rgba(r,canonical,pixels,320*240*4));
        CHECK(matches(pixels,0));
    }
    uint64_t outputs[2];oot_gpu_fi_output_counts(outputs);
    CHECK(outputs[0]==(direct?2u:0u)&&outputs[1]==(direct?0u:2u));
    uint64_t counts[4];oot_gpu_fi_copy_counts(counts);
    /* Partial fills must copy previous color, even with lazy snapshots. */
    CHECK(counts[0]>=2);
    /* Full clear needs no previous color. Compare the entire output. */
    p->step=1;p->command[0].words[0]=dl[6];
    CHECK(oot_fi_bind(p,BASE,BASE+BYTES));
    /* A wrong/unregistered prediction must use the actual target. */
    int full=oot_gpu_live_intermediate_slot(BASE,&extra,&addr,direct?FB+0x60000u:0);oot_fi_replay_close();
    oot_gpu_fi_output_counts(outputs);CHECK(outputs[1]==(direct?1u:3u));
    CHECK(full==1&&rg64_read_color_rgba(r,extra,pixels,320*240*4)&&matches(pixels,320));
    uint64_t after[4];oot_gpu_fi_copy_counts(after);
    const char *opt=getenv("RGDS_NATIVE_FI_OPT");
    if(opt&&!strcmp(opt,"0"))CHECK(after[0]==counts[0]+1);
    else CHECK(after[0]==counts[0]&&after[2]>counts[2]);
    CHECK(rg64_read_color_rgba(r,canonical,pixels,320*240*4)&&matches(pixels,0));
    CHECK(task());
    uint32_t same;uint64_t g,t;
    CHECK(oot_gpu_live_completed_color(FB,&same,&g,&t)&&t==2&&g!=gen);
    CHECK(rg64_read_color_rgba(r,same,pixels,320*240*4));
    CHECK(matches(pixels,320)&&dump(pixels,3));
    CHECK(*(const unsigned char*)(uintptr_t)FB==0x5a);
    CHECK(!mprotect(ram,BYTES,PROT_READ|PROT_WRITE));
    uint32_t marker_dl[]={0xff10013fu,FB,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0,0x54585434u,0xdf000000u,0};
    memcpy(ram,marker_dl,sizeof marker_dl);p->commands=0;
    CHECK(!mprotect(ram,BYTES,PROT_READ));
    CHECK(oot_fi_bind(p,BASE,BASE+BYTES));
    int marker=oot_gpu_live_intermediate_readonly(BASE,&extra,&addr);oot_fi_replay_close();
    CHECK(marker==1&&rg64_read_color_rgba(r,extra,pixels,320*240*4)&&matches(pixels,320));
    CHECK(!mprotect(ram,BYTES,PROT_READ|PROT_WRITE));
    /* The actual HD-background begin/end NOOP pair wraps normal drawing.
     * With no weak hook, both must be inert in a read-only pose, while the
     * ordinary fill still executes and the canonical red image survives. */
    uint32_t bg_dl[]={0xff10013fu,FB,0xef300000u,0,0,0x54585441u,
        0xf7000000u,0x07c107c1u,0xf6000000u|(1276u<<12)|956u,0,
        0,0x54585442u,0xdf000000u,0};
    memcpy(ram,bg_dl,sizeof bg_dl);
    CHECK(!mprotect(ram,BYTES,PROT_READ));
    CHECK(oot_fi_bind(p,BASE,BASE+BYTES));
    int bg=oot_gpu_live_intermediate_readonly(BASE,&extra,&addr);oot_fi_replay_close();
#ifdef RG64_TEST_HD_HOOK
    /* An externally supplied hook must not be invoked in a readonly pose. */
    CHECK(bg==0&&!strcmp(oot_gpu_fi_last_reason(),"hd_bg_begin")&&!hd_hook_calls);
#else
    CHECK(bg==1&&rg64_read_color_rgba(r,extra,pixels,320*240*4)&&matches(pixels,0));
#endif
    CHECK(rg64_read_color_rgba(r,canonical,pixels,320*240*4)&&matches(pixels,320));
    CHECK(!mprotect(ram,BYTES,PROT_READ|PROT_WRITE));
    marker_dl[9]=0x5a434007u;memcpy(ram,marker_dl,sizeof marker_dl);
    CHECK(!mprotect(ram,BYTES,PROT_READ));
    CHECK(oot_fi_bind(p,BASE,BASE+BYTES));
    marker=oot_gpu_live_intermediate_slot(BASE,&extra,&addr,direct?FB:0);oot_fi_replay_close();
    CHECK(marker==0&&!strcmp(oot_gpu_fi_last_reason(),"portrait_export"));
    CHECK(rg64_read_color_rgba(r,canonical,pixels,320*240*4)&&matches(pixels,320));
    CHECK(oot_fi_bind(p,BASE,BASE+BYTES));oot_gpu_fi_set_deadline(oot_gpu_now_ms()-1);
    marker=oot_gpu_live_intermediate_readonly(BASE,&extra,&addr);oot_gpu_fi_set_deadline(0);oot_fi_replay_close();
    CHECK(marker==0&&!strcmp(oot_gpu_fi_last_reason(),"pose_deadline"));
    CHECK(oot_gpu_live_completed_color(FB,&canonical,&g,&t)&&t==2);
    puts("FI isolated: full RGBA at four known positions, canonical generation unchanged, protected guest RAM");
    rc=0;
done:
    oot_fi_replay_close();
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(ram!=MAP_FAILED)munmap(ram,BYTES);
    free(p);free(pixels);return rc;
}
