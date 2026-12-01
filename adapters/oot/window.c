#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "sequence.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    SDL_Window *window;
    SDL_GameController *controller;
    SDL_LogOutputFunction old_log;
    void *old_log_data;
    SDL_atomic_t in_swap,swap_error;
} Window;
/* KMSDRM logs several swap failures without setting SDL_GetError().
 * Only video errors during swap count as swap failures; teardown messages
 * remain visible but cannot replace the first failure. */
static void log_output(void *data,int category,SDL_LogPriority priority,const char *message){
    Window *p=data;
    if(category==SDL_LOG_CATEGORY_VIDEO&&priority>=SDL_LOG_PRIORITY_ERROR&&SDL_AtomicGet(&p->in_swap))
        SDL_AtomicSet(&p->swap_error,1);
    if(p->old_log)p->old_log(p->old_log_data,category,priority,message);
}
static int poll_window(void *user,int *width,int *height){
    Window *p=user;
    SDL_Event e;
    while(SDL_PollEvent(&e)){
        if(e.type==SDL_QUIT||
           (e.type==SDL_KEYDOWN&&e.key.keysym.sym==SDLK_ESCAPE)||
           (e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_CLOSE)||
           (e.type==SDL_CONTROLLERBUTTONDOWN&&e.cbutton.button==SDL_CONTROLLER_BUTTON_BACK))
            return 0;
    }
    SDL_GL_GetDrawableSize(p->window,width,height);
    if(*width<=0||*height<=0){
        fprintf(stderr,"SDL drawable has no size\n");return -1;
    }
    return 1;
}
static int swap_window(void *user){
    Window *p=user;
    SDL_AtomicSet(&p->swap_error,0);SDL_AtomicSet(&p->in_swap,1);
    SDL_ClearError();SDL_GL_SwapWindow(p->window);
    SDL_AtomicSet(&p->in_swap,0);
    const char *error=SDL_GetError();
    if(SDL_AtomicGet(&p->swap_error)||(error&&*error)){
        fprintf(stderr,"SDL swap: %s\n",error&&*error?error:"KMSDRM video error (see preceding SDL log)");return 0;
    }
    return 1;
}
/* ROM/capture-free, bounded visible test of the same RGDS64 presentation
 * and SDL swap boundary. Four bright quadrants identify orientation.
 * No frame readback, no game interpreter, no runtime data. */
static int smoke_window(rg64 *r,Window *p,int width,int height,int frames,int hz,const int region[4]){
    static const uint8_t pattern[16]={
        0,0,255,255, 255,255,0,255,
        255,0,0,255, 0,255,0,255
    }; /* GL bottom row first: top red/green, bottom blue/yellow. */
    uint32_t color=rg64_color_create(r,2,2);
    if(!color||!rg64_color_upload(r,color,pattern,sizeof pattern)){
        fprintf(stderr,"Window smoke: color upload failed\n");return 0;
    }
    unsigned completed=0;const char *stage="poll";
    uint64_t start=SDL_GetPerformanceCounter(),freq=SDL_GetPerformanceFrequency();
    for(int i=0;i<frames;i++){
        stage="poll";
        int q=poll_window(p,&width,&height);
        if(q<0)goto failed;
        if(q==0)break;
        stage="refresh";
        if(!rg64_refresh_drawable(r,&width,&height))goto failed;
        int x=region[2]?region[0]:0,y=region[2]?region[1]:0;
        int rw=region[2]?region[2]:width,rh=region[2]?region[3]:height;
        if(rw<=0||rh<=0||x<0||y<0||x>width||rw>width-x||y>height||rh>height-y)goto failed;
        int dw=rw,dh=rh;
        if((int64_t)rw*3>(int64_t)rh*4)dw=(int)((int64_t)rh*4/3);
        else dh=(int)((int64_t)rw*3/4);
        stage="present";
        if(!rg64_present_color(r,color,x+(rw-dw)/2,y+(rh-dh)/2,dw,dh,0))goto failed;
        stage="default framebuffer";
        if(!rg64_bind_target(r,0,0))goto failed;
        stage="swap";
        if(!swap_window(p))goto failed;
        stage="refresh after swap";
        if(!rg64_refresh_drawable(r,&width,&height))goto failed;
        completed++;
        if(hz){
            double target=(double)completed*1000.0/hz;
            double elapsed=(double)(SDL_GetPerformanceCounter()-start)*1000.0/freq;
            if(target>elapsed)SDL_Delay((Uint32)(target-elapsed));
        }
    }
    stage="drain";
    rg64_stats stats;
    if(!rg64_wait_idle(r)||!rg64_get_stats(r,&stats)||
       stats.readbacks||stats.present_blits+stats.present_draws!=completed||!completed)goto failed;
    printf("Window smoke passed: frames=%u readbacks=%llu present_blits=%llu present_draws=%llu\n",
        completed,(unsigned long long)stats.readbacks,(unsigned long long)stats.present_blits,
        (unsigned long long)stats.present_draws);
    return 1;
failed:
    fprintf(stderr,"Window smoke first failure: stage=%s completed=%u\n",stage,completed);
    return 0;
}
static int number(const char *s,int min,int max,int *out){
    char *end;long n=strtol(s,&end,10);
    if(end==s||*end||n<min||n>max)return 0;
    *out=(int)n;return 1;
}
static int usage(const char *name){
    fprintf(stderr,"usage: %s [--frames N] [--hz N] [--display N] [--size W H] "
        "[--fullscreen] [--region X Y W H] [--present texture|blit] "
        "(--smoke | trusted-local.cap [...])\n",name);
    return 2;
}
int main(int argc,char **argv){
    int frames=120,hz=60,display=0,w=640,h=480,fullscreen=0,arg=1,region[4]={0};
    int smoke=0,present=RG64_PRESENT_TEXTURE;
    setvbuf(stdout,NULL,_IONBF,0);
    while(arg<argc&&argv[arg][0]=='-'){
        const char *opt=argv[arg++];
        if(!strcmp(opt,"--fullscreen")){fullscreen=1;continue;}
        if(!strcmp(opt,"--smoke")){smoke=1;continue;}
        if(!strcmp(opt,"--present")){
            if(arg>=argc)return usage(argv[0]);
            if(!strcmp(argv[arg],"texture"))present=RG64_PRESENT_TEXTURE;
            else if(!strcmp(argv[arg],"blit"))present=RG64_PRESENT_BLIT;
            else return usage(argv[0]);
            arg++;continue;
        }
        if(!strcmp(opt,"--size")){
            if(arg+1>=argc||!number(argv[arg],1,8192,&w)||!number(argv[arg+1],1,8192,&h))return usage(argv[0]);
            arg+=2;continue;
        }
        if(!strcmp(opt,"--region")){
            if(arg+3>=argc)return usage(argv[0]);
            for(int i=0;i<4;i++)if(!number(argv[arg+i],i<2?0:1,8192,&region[i]))return usage(argv[0]);
            arg+=4;continue;
        }
        if(arg>=argc)return usage(argv[0]);
        if(!strcmp(opt,"--frames")){if(!number(argv[arg],1,10000,&frames))return usage(argv[0]);}
        else if(!strcmp(opt,"--hz")){if(!number(argv[arg],0,240,&hz))return usage(argv[0]);}
        else if(!strcmp(opt,"--display")){if(!number(argv[arg],0,63,&display))return usage(argv[0]);}
        else return usage(argv[0]);
        arg++;
    }
    if(smoke?arg!=argc:(arg>=argc||argc-arg>16))return usage(argv[0]);
    SDL_SetMainReady();
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER)!=0){
        fprintf(stderr,"SDL init: %s\n",SDL_GetError());SDL_Quit();return 1;
    }
    Window p={0};SDL_GLContext ctx=NULL;
    SDL_LogGetOutputFunction(&p.old_log,&p.old_log_data);
    SDL_LogSetOutputFunction(log_output,&p);
    int rc=1;
    if(display>=SDL_GetNumVideoDisplays()){fprintf(stderr,"SDL display unavailable\n");goto done;}
    if(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES)<0||
       SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3)<0||
       SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0)<0||
       SDL_GL_SetAttribute(SDL_GL_RED_SIZE,8)<0||
       SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE,8)<0||
       SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,8)<0||
       SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE,8)<0||
       SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1)<0||
       SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS,0)<0){
        fprintf(stderr,"SDL GL attributes: %s\n",SDL_GetError());goto done;
    }
    Uint32 flags=SDL_WINDOW_OPENGL|SDL_WINDOW_ALLOW_HIGHDPI;
    if(fullscreen)flags|=SDL_WINDOW_FULLSCREEN_DESKTOP;
    else flags|=SDL_WINDOW_RESIZABLE;
    p.window=SDL_CreateWindow("RGDS64 capture presentation (not gameplay)",
        SDL_WINDOWPOS_CENTERED_DISPLAY(display),SDL_WINDOWPOS_CENTERED_DISPLAY(display),w,h,flags);
    if(!p.window){fprintf(stderr,"SDL window: %s\n",SDL_GetError());goto done;}
    ctx=SDL_GL_CreateContext(p.window);
    if(!ctx||SDL_GL_MakeCurrent(p.window,ctx)!=0){
        fprintf(stderr,"SDL GLES context: %s\n",SDL_GetError());goto done;
    }
    SDL_GL_GetDrawableSize(p.window,&w,&h);
    if(w<=0||h<=0)goto done;
    if(SDL_GL_SetSwapInterval(hz?1:0)!=0)
        fprintf(stderr,"SDL swap interval request unavailable: %s\n",SDL_GetError());
    for(int i=0;i<SDL_NumJoysticks();i++){
        if(SDL_IsGameController(i)&&(p.controller=SDL_GameControllerOpen(i)))break;
    }
    SDL_version version;SDL_GetVersion(&version);
    printf("Window: SDL=%u.%u.%u driver=%s display=%d drawable=%dx%d swap_interval=%d\n",
        version.major,version.minor,version.patch,SDL_GetCurrentVideoDriver(),display,w,h,SDL_GL_GetSwapInterval());
    char error[1024];rg64 *r=rg64_attach_current(w,h,error,sizeof error);
    if(!r){fprintf(stderr,"attach renderer: %s\n",error);goto done;}
    if(!rg64_refresh_drawable(r,&w,&h)||!rg64_set_present_mode(r,present)){
        fprintf(stderr,"Window: renderer drawable/presentation initialization failed\n");
        rg64_destroy(r);goto done;
    }
    printf("Window renderer: %s present=%s egl_drawable=%dx%d\n",rg64_gpu_name(r),
        present==RG64_PRESENT_TEXTURE?"texture":"blit",w,h);
    if(smoke){
        rc=smoke_window(r,&p,w,h,frames,hz,region)?0:1;
        rg64_destroy(r);
    }else{
        oot_sequence_platform platform={.user=&p,.poll=poll_window,.swap=swap_window,.hz=(unsigned)hz};
        memcpy(platform.region,region,sizeof region);
        rc=oot_sequence_run(r,w,h,(unsigned)frames,(unsigned)(argc-arg),argv+arg,&platform)?0:1;
    }
    printf("Window workload result: %d (before SDL teardown)\n",rc);
done:
    if(p.controller)SDL_GameControllerClose(p.controller);
    if(ctx)SDL_GL_DeleteContext(ctx);
    if(p.window)SDL_DestroyWindow(p.window);
    SDL_LogSetOutputFunction(p.old_log,p.old_log_data);
    SDL_Quit();return rc;
}
