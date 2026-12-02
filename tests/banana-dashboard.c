#include "rgds_menu_draw.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
static uint32_t pixels[320*240];
static unsigned height;
static void fill(void *ctx,int x,int y,int w,int h,unsigned rgb){
    const int *band=ctx;
    assert(x>=0&&y>=0&&w>0&&h>0&&x+w<=320&&y+h<=(int)height);
    for(int yy=y;yy<y+h;yy++){
        if(band&&(yy<band[0]||yy>=band[1]))continue;
        for(int xx=x;xx<x+w;xx++)pixels[yy*320+xx]=rgb;
    }
}
int main(void){
    const char *rows[]={"BOB-OMB BATTLEFIELD","ACT 1 / STARS 2/7","COINS 17 LIVES 4","POWER 8/8 TOTAL 9","SPEED 1X"};
    const char *metrics[]={"SWAPS 60.0/60 TICKS 30.0/30","P95 16.7 MAX 35.0 MS","CPU/CORE 80% RSS 47 MIB","GPU N/D","WORK 3.2 SETUP 0.4 SWAP 12.1 MS","PACE 0.2 MS PCM 528 FR"};
    float history[48];for(unsigned i=0;i<48;i++)history[i]=i==47?35:16.7f;
    for(int full=0;full<=1;full++){
        height=full?240:120;
        memset(pixels,0,sizeof pixels);
        rgds_menu_dashboard(fill,NULL,full,full,rows,5,metrics,6,history,48,16.7f);
        unsigned red=0,green=0;
        for(unsigned i=0;i<320*height;i++){red+=pixels[i]==0xf47777;green+=pixels[i]==0x7ccda3;}
        assert(red&&green&&pixels[0]);
        if(!full)for(unsigned i=320*120;i<320*240;i++)assert(!pixels[i]);
    }
    height=240;
    static uint32_t partial[320*240];
    rgds_menu_dashboard(fill,NULL,1,1,rows,5,metrics,6,history,48,16.7f);
    rows[2]="COINS 18 LIVES 4";
    int game[2]={0,108};
    rgds_menu_dashboard(fill,game,1,1,rows,5,metrics,6,history,48,16.7f);
    memcpy(partial,pixels,sizeof partial);
    rgds_menu_dashboard(fill,NULL,1,1,rows,5,metrics,6,history,48,16.7f);
    assert(!memcmp(partial,pixels,sizeof partial));
    metrics[1]="P95 17.1 MAX 33.0 MS";history[47]=33;
    int perf[2]={108,225};
    rgds_menu_dashboard(fill,perf,1,1,rows,5,metrics,6,history,48,16.7f);
    memcpy(partial,pixels,sizeof partial);
    rgds_menu_dashboard(fill,NULL,1,1,rows,5,metrics,6,history,48,16.7f);
    assert(!memcmp(partial,pixels,sizeof partial));
    rgds_menu_dashboard(fill,NULL,1,1,rows,5,NULL,0,NULL,0,0);
    puts("Dashboard: bounds, frame-budget colors, compact and companion modes passed");
}
