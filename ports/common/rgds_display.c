#define SDL_MAIN_HANDLED
#include "rgds_display.h"
#include <stdio.h>
static void log_sdl(void *p,int category,SDL_LogPriority priority,const char *msg){
    RgdsDisplay *d=p;
    if(atomic_load(&d->in_swap)&&category==SDL_LOG_CATEGORY_VIDEO&&priority>=SDL_LOG_PRIORITY_ERROR)
        atomic_store(&d->swap_error,1);
    if(d->log)d->log(d->log_data,category,priority,msg);
}
int rgds_display_open(RgdsDisplay *d,const char *title,int width,int height,int interval){
    if(!d||d->video||!title||width<1||height<1||interval<0||interval>1)return 0;
    atomic_init(&d->in_swap,0);atomic_init(&d->swap_error,0);
    SDL_SetMainReady();
    if(SDL_InitSubSystem(SDL_INIT_VIDEO)!=0)return 0;
    d->video=1;
    SDL_LogGetOutputFunction(&d->log,&d->log_data);
    SDL_LogSetOutputFunction(log_sdl,d);d->logging=1;
    const int attrs[][2]={{SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES},
        {SDL_GL_CONTEXT_MAJOR_VERSION,3},{SDL_GL_CONTEXT_MINOR_VERSION,0},
        {SDL_GL_RED_SIZE,8},{SDL_GL_GREEN_SIZE,8},{SDL_GL_BLUE_SIZE,8},
        {SDL_GL_ALPHA_SIZE,8},{SDL_GL_DOUBLEBUFFER,1},{SDL_GL_MULTISAMPLEBUFFERS,0}};
    for(unsigned i=0;i<sizeof attrs/sizeof attrs[0];i++)
        if(SDL_GL_SetAttribute(attrs[i][0],attrs[i][1])<0)return 0;
    d->window=SDL_CreateWindow(title,SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,width,height,
                                SDL_WINDOW_OPENGL|SDL_WINDOW_ALLOW_HIGHDPI);
    if(!d->window)return 0;
    d->context=SDL_GL_CreateContext(d->window);
    if(!d->context||SDL_GL_MakeCurrent(d->window,d->context)!=0)return 0;
    if(SDL_GL_SetSwapInterval(interval)!=0)
        fprintf(stderr,"[rgds-display] swap interval request: %s\n",SDL_GetError());
    return 1;
}
int rgds_display_size(RgdsDisplay *d,int *w,int *h){
    if(!d||!d->window||!w||!h)return 0;
    SDL_GL_GetDrawableSize(d->window,w,h);return *w>0&&*h>0;
}
int rgds_display_swap(RgdsDisplay *d){
    if(!d||!d->window)return 0;
    atomic_store(&d->swap_error,0);atomic_store(&d->in_swap,1);
    /* SDL2's void swap API can report failure through either the video
     * log or SDL_GetError. Do not confuse a previous optional call's
     * error (e.g. swap interval) with failure of this swap. */
    SDL_ClearError();
    SDL_GL_SwapWindow(d->window);atomic_store(&d->in_swap,0);
    const char *msg=SDL_GetError();
    if(atomic_load(&d->swap_error)||(msg&&*msg)){
        fprintf(stderr,"[rgds-display] swap failed: %s\n",msg&&*msg?msg:"SDL video error (see preceding log)");
        return 0;
    }
    return 1;
}
int rgds_display_quit_requested(RgdsDisplay *d){
    if(!d||!d->window)return 0;
    SDL_Event e;int quit=0;
    while(SDL_PollEvent(&e))
        if(e.type==SDL_QUIT||(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_CLOSE&&
           e.window.windowID==SDL_GetWindowID(d->window)))quit=1;
    return quit;
}
void rgds_display_close(RgdsDisplay *d){
    if(!d)return;
    if(d->context)SDL_GL_DeleteContext(d->context);
    if(d->window)SDL_DestroyWindow(d->window);
    if(d->logging)SDL_LogSetOutputFunction(d->log,d->log_data);
    if(d->video)SDL_QuitSubSystem(SDL_INIT_VIDEO);
    d->context=NULL;d->window=NULL;d->logging=d->video=0;
}
