#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "sequence.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    SDL_Window *window;
    SDL_GameController *controller;
} Window;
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
    SDL_ClearError();SDL_GL_SwapWindow(p->window);
    const char *error=SDL_GetError();
    if(error&&*error){fprintf(stderr,"SDL swap: %s\n",error);return 0;}
    return 1;
}
static int number(const char *s,int min,int max,int *out){
    char *end;long n=strtol(s,&end,10);
    if(end==s||*end||n<min||n>max)return 0;
    *out=(int)n;return 1;
}
static int usage(const char *name){
    fprintf(stderr,"usage: %s [--frames N] [--hz N] [--display N] [--size W H] "
        "[--fullscreen] [--region X Y W H] trusted-local.cap [...]\n",name);
    return 2;
}
int main(int argc,char **argv){
    int frames=120,hz=60,display=0,w=640,h=480,fullscreen=0,arg=1,region[4]={0};
    while(arg<argc&&argv[arg][0]=='-'){
        const char *opt=argv[arg++];
        if(!strcmp(opt,"--fullscreen")){fullscreen=1;continue;}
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
    if(arg>=argc||argc-arg>16)return usage(argv[0]);
    SDL_SetMainReady();
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER)!=0){
        fprintf(stderr,"SDL init: %s\n",SDL_GetError());SDL_Quit();return 1;
    }
    Window p={0};SDL_GLContext ctx=NULL;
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
    oot_sequence_platform platform={.user=&p,.poll=poll_window,.swap=swap_window,.hz=(unsigned)hz};
    memcpy(platform.region,region,sizeof region);
    rc=oot_sequence_run(r,w,h,(unsigned)frames,(unsigned)(argc-arg),argv+arg,&platform)?0:1;
done:
    if(p.controller)SDL_GameControllerClose(p.controller);
    if(ctx)SDL_GL_DeleteContext(ctx);
    if(p.window)SDL_DestroyWindow(p.window);
    SDL_Quit();return rc;
}
