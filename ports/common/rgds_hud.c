#include "rgds_hud.h"
#include <stdio.h>
#define WHITE 0xf0f0f0u
#define MUTED 0x9aa4adu
#define CPU 0xe3b568u
#define GPU 0x90c3eau
#define FPS 0x9ee4acu
#define BG 0x101820u
static void text(RgdsMenuRect r,void *p,int x,int y,int w,int scale,const char *s,unsigned color){
    rgds_text_draw(r,p,RGDS_HUD_W,RGDS_HUD_H,x,y,w,scale,s,color);
}
static void pct(char b[16],double v){
    if(!(v>=0&&v<=100))snprintf(b,16,"--");
    else snprintf(b,16,"%.0f%%",v);
}
static void bar(RgdsMenuRect r,void *p,int x,int y,int w,double v,unsigned color){
    r(p,x,y,w,4,0x34404bu);
    if(v>=0&&v<=100){int fill=(int)(w*v/100.0+.5);if(fill)r(p,x,y,fill,4,color);}
}
void rgds_hud_draw(RgdsMenuRect r,void *p,const RgdsTelemetrySample *v,double fps,unsigned target){
    if(!r||!v)return;
    char a[16],b[16],line[64];
    r(p,0,0,RGDS_HUD_W,RGDS_HUD_H,BG);
    if(fps>=0)snprintf(line,sizeof line,"FPS %.1f / %u",fps,target);
    else snprintf(line,sizeof line,"FPS -- / %u",target);
    text(r,p,10,10,236,2,line,FPS);
    r(p,10,32,236,1,0x34404bu);
    text(r,p,10,40,236,1,"CPU / PER CORE",MUTED);
    if(v->cores>4)text(r,p,154,40,92,1,"FIRST 4",MUTED);
    for(unsigned i=0;i<4;i++){
        int x=10+122*(int)(i%2),y=54+20*(int)(i/2);
        pct(a,v->cpu[i]);snprintf(line,sizeof line,"C%u %s",i,a);
        text(r,p,x,y,114,1,line,WHITE);bar(r,p,x,y+10,110,v->cpu[i],CPU);
    }
    r(p,10,96,236,1,0x34404bu);
    pct(a,v->gpu);snprintf(line,sizeof line,"GPU%s %s",v->gpu_source==2?" ENG":"",a);
    text(r,p,10,104,236,2,line,GPU);
    if(v->gpu_source==2){pct(a,v->fragment);pct(b,v->tiler);snprintf(line,sizeof line,"FRAG %s  TILER %s",a,b);}
    else if(v->gpu_mhz>0)snprintf(line,sizeof line,"%.0f MHZ",v->gpu_mhz);
    else snprintf(line,sizeof line,"LOAD %s",v->gpu_source==1?"DEVFREQ":"UNAVAILABLE");
    text(r,p,10,123,236,1,line,MUTED);
    r(p,10,137,236,1,0x34404bu);
    if(v->ram_used_mib>=0&&v->ram_total_mib>0)
        snprintf(line,sizeof line,"RAM %.0f/%.0f MIB",v->ram_used_mib,v->ram_total_mib);
    else snprintf(line,sizeof line,"RAM --");
    text(r,p,10,145,236,2,line,WHITE);
    bar(r,p,10,165,236,v->ram_total_mib>0?100*v->ram_used_mib/v->ram_total_mib:-1,GPU);
    text(r,p,10,180,236,1,"HOST FPS / NOT PANEL FLIPS",MUTED);
}
