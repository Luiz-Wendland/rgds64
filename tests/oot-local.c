#define _GNU_SOURCE
#include "rg64_oot_local.h"
#ifndef TEST_DSO_ISOLATION
#include <SDL2/SDL.h>
#endif
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "rg64_oot_zc_wire.h"
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"local test line %d: %s\n",__LINE__,#x);goto done;}}while(0)
#ifdef TEST_DSO_ISOLATION
/* Export intentionally conflicting donor symbols from the game executable.
 * The DSO must resolve its own hidden interpreter state, not these globals. */
uint32_t gx_ram_end=0xdeadbeefu;
void gx_rdp_init(void){fprintf(stderr,"interposed donor initializer\n");_Exit(91);}
#endif
typedef struct {rg64_oot_local *s;uintptr_t addr;} Vi;
static void *vi_thread(void *p){Vi *v=p;return (void*)(uintptr_t)!rg64_oot_local_vi(v->s,v->addr);}
static int wait_present(rg64_oot_local *s,uint64_t want,rg64_oot_local_stats *st){
    const struct timespec wait={0,5000000};
    for(int i=0;i<400;i++){
        if(!rg64_oot_local_get_stats(s,st))return 0;
        if(st->submitted_presents>=want)return st->submitted_presents==want;
        nanosleep(&wait,NULL);
    }
    return 0;
}
#ifndef TEST_DSO_ISOLATION
static int finger(Uint32 type,float x,float y){
    SDL_Event e={0};e.type=type;e.tfinger.touchId=1;e.tfinger.fingerId=1;
    e.tfinger.x=x;e.tfinger.y=y;return SDL_PushEvent(&e)==1;
}
static int wait_touch(rg64_oot_local *s,unsigned page,unsigned row,unsigned hud,unsigned fps,unsigned want){
    const struct timespec wait={0,2000000};
    for(int i=0;i<200;i++){
        unsigned got=rg64_oot_local_touch_action(s,page,row,hud,fps);
        if(got)return got==want;
        nanosleep(&wait,NULL);
    }
    return want==0;
}
#endif
int main(int argc,char **argv){
    int dobra=argc==2&&(!strcmp(argv[1],"--dobra")||!strcmp(argv[1],"--window-dobra"));
    int window=argc==2&&(!strcmp(argv[1],"--window")||!strcmp(argv[1],"--window-dobra"));
    if(argc>1&&!window&&!dobra)return 2;
    if(dobra&&setenv("RGDS_NATIVE_DOBRA","1",1))return 2;
    const uintptr_t base=0x80000000u,color=base+0x10000u;
    const uint32_t bytes=4u<<20;
    int rc=1;rg64_oot_local *s=NULL;
    void *ram=mmap((void*)base,bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(ram==(void*)base);
    uint32_t *dl=ram;uint8_t *fb=(void*)color;
    uint32_t fill[]={0xff10013fu,(uint32_t)color,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(dl,fill,sizeof fill);memset(fb,0x5a,320*240*2);
    rg64_oot_local_config cfg={RG64_OOT_LOCAL_ABI,(uint32_t)(base+bytes),window,640,dobra?960:480,640,480,0,dobra};
    char error[512]={0};s=rg64_oot_local_start(&cfg,error,sizeof error);
    if(!s)fprintf(stderr,"%s\n",error);
    CHECK(s);
    Vi v={s,color};pthread_t thread;void *result=(void*)1;
    CHECK(!pthread_create(&thread,NULL,vi_thread,&v)&&!pthread_join(thread,&result)&&!result);
    rg64_oot_local_stats st;
    CHECK(rg64_oot_local_get_stats(s,&st)&&st.submitted_presents==0);
    uint32_t commands;
    CHECK(rg64_oot_local_task(s,base,&commands)&&commands>0);
    CHECK(wait_present(s,1,&st)&&st.tasks==1&&st.gpu.readbacks==0&&st.swaps==(unsigned)window);
    CHECK(fb[0]==0x5a&&fb[1]==0x5a);
    CHECK(rg64_oot_local_sync(s,color,320*240*2)&&fb[0]==0xf8&&fb[1]==1);
    fill[5]=0x07c107c1;memcpy(dl,fill,sizeof fill);
    CHECK(rg64_oot_local_task(s,base,&commands));
    /* Rendering another task into the same address without a fresh VI must
       not publish a second frame. The task is synchronous; wait several ticks. */
    const struct timespec delay={0,30000000};nanosleep(&delay,NULL);
    CHECK(rg64_oot_local_get_stats(s,&st)&&st.submitted_presents==1);
    CHECK(rg64_oot_local_vi(s,color));
    CHECK(wait_present(s,2,&st)&&st.tasks==2&&st.swaps==(unsigned)window*2);
    CHECK(rg64_oot_local_sync(s,color,320*240*2)&&fb[0]==7&&fb[1]==0xc1);
    CHECK(rg64_oot_local_vi(s,0)&&wait_present(s,3,&st));
    CHECK(st.swaps==(unsigned)window*3&&!rg64_oot_local_failed(s));
    CHECK(!rg64_oot_local_ui(s,2|RG64_ZC_UI_OPEN)); /* no false 60 target */
    CHECK(rg64_oot_local_ui(s,RG64_ZC_UI_OPEN)&&wait_present(s,4,&st));
    CHECK(rg64_oot_local_ui(s,RG64_ZC_UI_OPEN|RG64_ZC_UI_EXIT_ROW)&&wait_present(s,5,&st));
    CHECK(rg64_oot_local_ui(s,0)&&wait_present(s,6,&st));
    CHECK(st.menu_redraws==3&&st.menu_swaps==(unsigned)window*3&&st.tasks==2);
    CHECK(!rg64_oot_local_menu(s,RG64_LOCAL_MENU_MAIN,5,0));
    CHECK(!rg64_oot_local_menu(s,RG64_LOCAL_MENU_CONFIRM,2,0));
    CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_MAIN,0,0)&&wait_present(s,7,&st));
    CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_CONTROLS,3,0)&&wait_present(s,8,&st));
    CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_CONFIRM,1,0)&&wait_present(s,9,&st));
    CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_CLOSED,0,1)&&wait_present(s,10,&st));
    CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_CLOSED,0,0)&&wait_present(s,11,&st));
    CHECK(st.menu_redraws==8&&st.tasks==2);
#ifndef TEST_DSO_ISOLATION
    if(window&&dobra){
        /* Whole-stack coordinates. Upper panel is never interactive. */
        CHECK(finger(SDL_FINGERDOWN,.5f,.25f)&&finger(SDL_FINGERUP,.5f,.25f));
        CHECK(wait_touch(s,RG64_LOCAL_MENU_CLOSED,0,0,20,0));
        CHECK(finger(SDL_FINGERDOWN,.5f,.75f)&&finger(SDL_FINGERUP,.5f,.75f));
        CHECK(wait_touch(s,RG64_LOCAL_MENU_CLOSED,0,0,20,RG64_LOCAL_TOUCH_OPEN));
        CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_MAIN,0,0)&&wait_present(s,12,&st));
        /* row 1 at logical y=174; screen normalized ~= .727 */
        CHECK(finger(SDL_FINGERDOWN,.5f,.727f)&&finger(SDL_FINGERUP,.5f,.727f));
        CHECK(wait_touch(s,RG64_LOCAL_MENU_MAIN,0,0,20,RG64_LOCAL_TOUCH_ROW0+1));
        CHECK(finger(SDL_FINGERDOWN,.5f,.727f)&&finger(SDL_FINGERMOTION,.5f,.25f)&&finger(SDL_FINGERUP,.5f,.727f));
        CHECK(wait_touch(s,RG64_LOCAL_MENU_MAIN,0,0,20,0));
        CHECK(rg64_oot_local_menu(s,RG64_LOCAL_MENU_CLOSED,0,0)&&wait_present(s,13,&st));
    }
#endif
    rg64_oot_local_stop(s);
    CHECK(!rg64_oot_local_task(s,base,&commands)&&!rg64_oot_local_vi(s,color));
#ifdef TEST_DSO_ISOLATION
    CHECK(gx_ram_end==0xdeadbeefu);
#endif
    puts("Native threaded OoT: direct guest data, VI, color sync, teardown passed");
    rc=0;
done:
    rg64_oot_local_destroy(s);
    if(ram!=MAP_FAILED)munmap(ram,bytes);
    return rc;
}
