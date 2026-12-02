#include "rgds_display.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Interpose only SDL's actual swap. SDL's real thread-local error API
 * and our production display code are exercised without a DRM device. */
static RgdsDisplay *active;
static int mode,called;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"display test line %d: %s\n",__LINE__,#x);exit(1);} }while(0)
void __wrap_SDL_GL_SwapWindow(SDL_Window *w){
    CHECK(w==active->window&&atomic_load(&active->in_swap));
    CHECK(!*SDL_GetError());called++;
    if(mode==1)SDL_SetError("injected EGL swap failure");
    if(mode==2)atomic_store(&active->swap_error,1);
}
int main(void){
    RgdsDisplay d={0};
    atomic_init(&d.in_swap,0);atomic_init(&d.swap_error,0);
    CHECK(!rgds_display_swap(&d));
    d.window=(SDL_Window*)&d;active=&d;
    SDL_SetError("stale optional swap interval failure");
    CHECK(rgds_display_swap(&d)&&called==1&&!atomic_load(&d.in_swap));
    mode=1;CHECK(!rgds_display_swap(&d)&&called==2);
    CHECK(!strcmp(SDL_GetError(),"injected EGL swap failure"));
    mode=2;CHECK(!rgds_display_swap(&d)&&called==3);
    mode=0;CHECK(rgds_display_swap(&d)&&called==4&&!atomic_load(&d.swap_error));
    puts("Native display: stale error cleared, both swap failure channels rejected, next call clean");
    return 0;
}
