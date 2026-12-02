#define _POSIX_C_SOURCE 200809L
#include "panfrost_profile.h"
#include <glob.h>
#include <stdio.h>
#include <string.h>

static int state(const char *path) {
    FILE *f=fopen(path,"r"); if(!f)return -1;
    int v=-1; char extra;
    int n=fscanf(f,"%d %c",&v,&extra);
    fclose(f);
    return n==1&&(v==0||v==1)?v:-1;
}
static int set_state(const char *path,int v) {
    FILE *f=fopen(path,"w"); if(!f)return 0;
    int ok=fprintf(f,"%d\n",v)==2;
    if(fclose(f))ok=0;
    return ok&&state(path)==v;
}
int rg64_panfrost_profile_open(Rg64PanfrostProfile *p,const char *path) {
    if(!p||p->active||p->changed||!path||strlen(path)>=sizeof p->path)return 0;
    int prior=state(path);
    if(prior<0)return 0;
    strcpy(p->path,path);
    if(prior==0){
        p->changed=1;
        if(!set_state(path,1)){
            if(state(path)==0)p->changed=0;
            return 0;
        }
    }
    p->active=1;
    return 1;
}
int rg64_panfrost_profile_discover(Rg64PanfrostProfile *p) {
    glob_t g={0};
    int result=0;
    /* Refuse ambiguous multi-GPU hosts. Use the documented Panfrost ABI. */
    if(!glob("/sys/bus/platform/drivers/panfrost/*.gpu/profiling",0,NULL,&g)&&g.gl_pathc==1)
        result=rg64_panfrost_profile_open(p,g.gl_pathv[0]);
    globfree(&g);
    return result;
}
int rg64_panfrost_profile_close(Rg64PanfrostProfile *p) {
    if(!p)return 0;
    if(p->changed&&state(p->path)!=0&&!set_state(p->path,0))return 0;
    memset(p,0,sizeof *p);
    return 1;
}
