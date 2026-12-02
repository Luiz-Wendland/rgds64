#define _GNU_SOURCE
#include "zc_overlay.h"
#include "zc_capture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"diagnostics test failed %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    int rc=1;char err[512],tmp[]="/tmp/rg64-diagnostics-XXXXXX";
    char *dir=mkdtemp(tmp);rg64 *r=NULL;ZcOverlay hud={0};ZcCapture cap={.fd=-1};
    unsigned char *pixels=NULL;
    char a[512]={0},b[512]={0},req[512]={0};
    CHECK(dir);
    r=rg64_create(640,480,err,sizeof err);CHECK(r);
    uint32_t color=rg64_color_create(r,320,240);CHECK(color);
    const float red[4]={1,0,0,1};
    CHECK(rg64_bind_target(r,color,0)&&rg64_begin(r,red));
    CHECK(rg64_bind_target(r,0,0)&&rg64_present_color(r,color,0,0,320,240,0));
    rg64_zc_control control={0};rg64_timing timing={0};
    ZcHudStats st={.tasks=1,.presents=1,.task=&timing,.depth=&timing,.swap=&timing};
    zc_overlay_init(&hud,1);
    CHECK(zc_overlay_draw(&hud,r,&control,&st,640,240,240,1000000000ull));
    CHECK(hud.color&&!hud.disabled);
    rg64_stats stats;CHECK(rg64_get_stats(r,&stats)&&stats.readbacks==0);
    /* Verify lower overlay does not disturb the top's red pixels. */
    unsigned char pixel[4];CHECK(rg64_read_pixel(r,160,120,pixel)&&pixel[0]==255&&pixel[1]==0);
    CHECK(rg64_read_pixel(r,320,300,pixel)&&pixel[0]!=255);
    CHECK(!setenv("RG64_ZC_CAPTURE_DIR",dir,1)&&!setenv("RG64_ZC_CAPTURE_AT","2",1));
    zc_capture_init(&cap);CHECK(cap.fd>=0);
    CHECK(!zc_capture_wanted(&cap,1,1000000000ull));
    CHECK(zc_capture_wanted(&cap,2,1000000001ull));
    zc_capture_pair(&cap,r,color,320,240,2,1,1,1000000001ull);
    CHECK(cap.done==1&&cap.reads==2);
    snprintf(a,sizeof a,"%s/p2-t1-1000000001-gpu.ppm",dir);
    snprintf(b,sizeof b,"%s/p2-t1-1000000001-top.ppm",dir);
    struct stat sa,sb;CHECK(!stat(a,&sa)&&!stat(b,&sb)&&sa.st_size==sb.st_size);
    FILE *fa=fopen(a,"rb"),*fb=fopen(b,"rb");
    if(!fa||!fb){if(fa)fclose(fa);if(fb)fclose(fb);goto done;}
    int same=1;for(;;){int x=fgetc(fa),y=fgetc(fb);if(x!=y){same=0;break;}if(x==EOF)break;}
    fclose(fa);fclose(fb);CHECK(same);
    snprintf(req,sizeof req,"%s/request",dir);
    FILE *f=fopen(req,"w");CHECK(f);fclose(f);
    CHECK(zc_capture_wanted(&cap,3,2000000000ull));
    CHECK(access(req,F_OK)!=0);
    rc=0;
done:
    free(pixels);zc_capture_close(&cap);zc_overlay_close(&hud);rg64_destroy(r);
    if(a[0])unlink(a);if(b[0])unlink(b);if(req[0])unlink(req);if(dir)rmdir(dir);
    if(!rc)puts("independent lower HUD, paired capture, trigger and readback counters passed");
    return rc;
}
