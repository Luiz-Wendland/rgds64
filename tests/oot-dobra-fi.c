#define _GNU_SOURCE
#include "rg64_oot_native.h"
#include "rg64_fi_wire.h"
#include "dobra.h"
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define BASE 0x80000000u
#define FB (BASE+0x10000u)
#define BYTES (4u<<20)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"Dobra FI:%d %s\n",__LINE__,#x);goto done;}}while(0)
/* Actual donor fill commands and resident images; synthetic lower panel.
 * Readback is test-only, at composition boundary, not during replay. */
typedef struct {
    rg64_oot_native *n;
    const void *pixels;
    unsigned submissions,draws;
    int left_red,right_red,lower_blue,fail_swap;
} Fixture;
static int draw(void *p,const DobraLayer *layer,DobraRect rect,int clear){
    Fixture *f=p;f->draws++;
    if(clear&&layer->image==1)
        return rg64_oot_native_draw_prepared(f->n,rect.x,rect.y,rect.w,rect.h);
    if(!clear&&layer->image==2)
        return rg64_oot_native_overlay(f->n,f->pixels,16,12,rect.x,rect.y,rect.w,rect.h);
    return 0;
}
static int pixel(int x,int y,int r,int g,int b){
    unsigned char p[4]={0};glReadPixels(x,479-y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,p);
    if(glGetError()!=GL_NO_ERROR||p[0]!=r||p[1]!=g||p[2]!=b){
        fprintf(stderr,"pixel (%d,%d)=%u,%u,%u expected %d,%d,%d\n",x,y,p[0],p[1],p[2],r,g,b);return 0;
    }return 1;
}
static int submit(void *p){
    Fixture *f=p;f->submissions++;
    return !f->fail_swap&&pixel(40,120,f->left_red?255:0,f->left_red?0:255,0)&&
        pixel(280,120,f->right_red?255:0,f->right_red?0:255,0)&&
        pixel(160,360,0,0,f->lower_blue?255:0);
}
int main(void){
    int rc=1;rg64_oot_native *n=NULL;
    rg64_fi_packet *p=calloc(2,sizeof *p);
    void *ram=mmap((void*)(uintptr_t)BASE,BYTES,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(p&&ram==(void*)(uintptr_t)BASE);
    uint32_t dl[]={0xff10013fu,FB,0xef300000u,0,0xf7000000u,0x07c107c1u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(ram,dl,sizeof dl);memset((void*)(uintptr_t)FB,0x5a,320*240*2);
    char err[512];n=rg64_oot_native_open(BASE+BYTES,320,480,0,err,sizeof err);CHECK(n);
    unsigned char blue[16*12*4];
    for(unsigned i=0;i<16*12;i++){blue[4*i]=blue[4*i+1]=0;blue[4*i+2]=blue[4*i+3]=255;}
    Fixture f={.n=n,.pixels=blue,.lower_blue=1};
    const DobraLayer upper={1,4,3,0},lower={2,4,3,0};
    const DobraBackend ops={draw,submit};DobraOutput out={0};
    uint32_t commands;Rg64NativeFiBatch batch={0};
    CHECK(rg64_oot_native_task(n,BASE,&commands));
    CHECK(rg64_oot_native_prepare_present(n,FB,0)==RG64_NATIVE_PRESENTED);
    CHECK(dobra_present(&out,320,480,320,240,&upper,&lower,&ops,&f)==DOBRA_OK);
    f.pixels=NULL;
    /* Two different rectangle substitutions into the new canonical red
     * frame. Sample points distinguish both from the green previous frame
     * and from the final red frame. Preserve cached lower panel. */
    dl[5]=0xf801f801u;memcpy(ram,dl,sizeof dl);
    for(unsigned i=0;i<2;i++){
        p[i].magic=RG64_FI_MAGIC;p[i].version=RG64_FI_VERSION;
        p[i].dl=BASE;p[i].end=BASE+BYTES;p[i].step=i+1;
        p[i].commands=1;p[i].command[0].addr=BASE+24;
        p[i].command[0].words[0]=0xf6000000u|((i?1196u:636u)<<12)|956u;
    }
    CHECK(!mprotect(ram,BYTES,PROT_READ));
    CHECK(rg64_oot_native_task_fi(n,BASE,&commands,60,p,p+1,sizeof *p,&batch)&&batch.mask==7);
    CHECK(rg64_oot_native_fi_select(n,FB,&batch));
    for(unsigned i=0;i<3;i++){
        f.left_red=1;f.right_red=i!=0;
        CHECK(rg64_oot_native_prepare_fi(n,&batch,i)==RG64_NATIVE_PRESENTED);
        CHECK(dobra_present(&out,320,480,320,240,&upper,&lower,&ops,&f)==DOBRA_OK);
    }
    /* A missing lower panel must clear its stale pixels, not retain them. */
    f.lower_blue=0;CHECK(rg64_oot_native_prepare_present(n,FB,1)==RG64_NATIVE_PRESENTED);
    CHECK(dobra_present(&out,320,480,320,240,&upper,NULL,&ops,&f)==DOBRA_OK);
    rg64_stats s;uint64_t tasks,presents;
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&tasks==2&&presents==5&&s.readbacks==0);
    CHECK(out.submitted==5&&f.submissions==5&&f.draws==9&&*(const unsigned char*)(uintptr_t)FB==0x5a);
    f.fail_swap=1;CHECK(rg64_oot_native_prepare_present(n,FB,1)==RG64_NATIVE_PRESENTED);
    CHECK(dobra_present(&out,320,480,320,240,&upper,NULL,&ops,&f)==DOBRA_SWAP_FAILED);
    CHECK(dobra_present(&out,320,480,320,240,&upper,NULL,&ops,&f)==DOBRA_OUTPUT_BLOCKED);
    CHECK(out.submitted==5&&f.submissions==6&&f.draws==10);
    puts("Dobra + native FI: 2 canonical tasks, 3 pose/canonical images, cached lower panel, pixel checks, single submit, swap latch");
    rc=0;
done:
    if(n)rg64_oot_native_close(n);
    if(ram!=MAP_FAILED)munmap(ram,BYTES);
    free(p);return rc;
}
