#include "rgds_gles_panels.h"
#include "rgds_pixel_panel.h"
#include <SDL2/SDL.h>
#include <assert.h>
#include <stdio.h>
static void pixel(int x,int y,int r,int g,int b)
{
    unsigned char rgb[4]={0};
    glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
    assert(rgb[0]==r && rgb[1]==g && rgb[2]==b);
}
int main(void)
{
    assert(SDL_Init(SDL_INIT_VIDEO)==0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
    SDL_Window *window=SDL_CreateWindow("MK64 panels",0,0,1024,1536,SDL_WINDOW_OPENGL);
    assert(window);
    SDL_GLContext gl=SDL_GL_CreateContext(window);
    assert(gl);
    const uint32_t game[]={0xFFFF0000,0xFFFF0000,0xFF00FF00,0xFF00FF00};
    const uint32_t ui[]={0xFF0000FF,0xFF0000FF,0xFFFF00FF,0xFFFF00FF};
    RgdsPixelPanel top={0}, lower={0};
    assert(rgds_pixel_panel_upload(&top,game,2,2));
    assert(rgds_pixel_panel_upload(&lower,ui,2,2));
    assert(rgds_gles_compose_panels(top.fbo,2,2,1024,1536,true,false,0,0,0)==RGDS_COMPOSE_OK);
    rgds_pixel_panel_draw(&lower,1024,768,0);
    pixel(512,1400,255,0,0);
    pixel(512,900,0,255,0);
    pixel(512,700,0,0,255);
    pixel(512,50,255,0,255);
    pixel(10,1000,0,0,0);
    assert(glGetError()==GL_NO_ERROR);
    rgds_pixel_panel_destroy(&lower);
    rgds_pixel_panel_destroy(&top);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(window);
    SDL_Quit();
    puts("GLES: upright top and companion panels, correct bounds and no mirrored pixels");
}
