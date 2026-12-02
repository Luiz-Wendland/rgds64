/* Synthetic FBO test, no game or target hardware. */
#include <assert.h>
#include <stdio.h>
#include <SDL2/SDL.h>
#include "rgds_gles_panels.h"

static void overlay(RgdsMenuRect fill, void *ctx, int width, int height, void *user)
{
    const int *expected = user;
    assert(width == expected[0] && height == expected[1]);
    fill(ctx, 0, 0, width, height, 0x203040);
}

static void pixel(int x, int y, unsigned r, unsigned g, unsigned b)
{
    unsigned char px[4];
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert(px[0] == r && px[1] == g && px[2] == b);
}

int main(void)
{
    assert(SDL_setenv("SDL_VIDEODRIVER", "offscreen", 1) == 0);
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES) == 0);
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3) == 0);
    SDL_Window *w = SDL_CreateWindow("RGDS panel contract", 0, 0, 1024, 1536, SDL_WINDOW_OPENGL);
    assert(w);
    SDL_GLContext c = SDL_GL_CreateContext(w);
    assert(c);

    GLuint source, color;
    glGenFramebuffers(1, &source);
    glBindFramebuffer(GL_FRAMEBUFFER, source);
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 320, 240);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnable(GL_SCISSOR_TEST);
    glScissor(1, 2, 3, 4);
    glClearColor(.25f, .5f, .75f, 1);
    glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    int expected[2] = {1024, 768};
    assert(rgds_gles_compose_panels(source, 320, 240, 1024, 768,
        true, false, overlay, expected, NULL) == RGDS_COMPOSE_BAD_STACK);
    assert(rgds_gles_compose_panels(source, 320, 240, 0, 0,
        false, false, overlay, expected, NULL) == RGDS_COMPOSE_SKIPPED);
    assert(rgds_gles_compose_panels(source, 320, 240, 1024, 1536,
        true, false, overlay, expected, NULL) == RGDS_COMPOSE_OK);
    pixel(512, 1111, 0, 255, 0);
    pixel(512, 333, 0x20, 0x30, 0x40);
    GLint b[4], fbo;
    GLfloat clear[4];
    GLboolean mask[4];
    glGetIntegerv(GL_SCISSOR_BOX, b);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    assert(glIsEnabled(GL_SCISSOR_TEST) && !fbo);
    assert(b[0] == 1 && b[1] == 2 && b[2] == 3 && b[3] == 4);
    assert(clear[0] == .25f && clear[1] == .5f && clear[2] == .75f);
    assert(mask[0] && !mask[1] && mask[2] && !mask[3]);
    assert(rgds_gles_compose_panels(source, 320, 240, 1024, 1536,
        true, true, overlay, expected, NULL) == RGDS_COMPOSE_OK);
    pixel(512, 1111, 0x20, 0x30, 0x40);
    pixel(512, 333, 0, 0, 0);
    /* Prepare a separate cached red companion FBO and verify both clear
     * strategies give identical pixels, including old lower-panel contents. */
    GLuint layer_fbo,layer_color;
    glGenFramebuffers(1,&layer_fbo);glBindFramebuffer(GL_FRAMEBUFFER,layer_fbo);
    glGenRenderbuffers(1,&layer_color);glBindRenderbuffer(GL_RENDERBUFFER,layer_color);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,320,240);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,layer_color);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glClearColor(1,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    RgdsBlitLayer layer={layer_fbo,0,0,320,240,0,0,1024,768};
    for(unsigned skip=0;skip<2;skip++){
        assert(rgds_gles_compose_layers(source,320,240,1024,1536,true,false,
            NULL,NULL,NULL,false,false,NULL,NULL,&layer,skip)!=RGDS_COMPOSE_BAD_STACK);
        pixel(0,0,255,0,0);pixel(1023,767,255,0,0);
        pixel(0,768,0,255,0);pixel(1023,1535,0,255,0);
    }
    /* Integer scaling leaves borders, so skip-clear must be refused. */
    assert(rgds_gles_compose_layers(source,320,240,1024,1536,true,false,
        NULL,NULL,NULL,false,true,NULL,NULL,&layer,true)==RGDS_COMPOSE_OK);
    pixel(0,1000,0,0,0);pixel(512,1000,0,255,0);
    glDeleteFramebuffers(1,&layer_fbo);glDeleteRenderbuffers(1,&layer_color);
    assert(glGetError() == GL_NO_ERROR);
    glDeleteFramebuffers(1, &source);
    glDeleteRenderbuffers(1, &color);
    SDL_GL_DeleteContext(c);
    SDL_DestroyWindow(w);
    SDL_Quit();
    puts("GLES panels: top/bottom routing, single owner and GL state restoration passed");
    return 0;
}
