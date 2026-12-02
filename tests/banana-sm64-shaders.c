/* Exercise the prepared SM64 GLES backend, not replacement shaders. */
#include <assert.h>
#include <SDL2/SDL.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include "gfx_opengl.c"
static void check_pixel(unsigned r,unsigned g,unsigned b){
    unsigned char px[4];glReadPixels(32,24,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px);
    assert(glGetError()==GL_NO_ERROR);
    assert(px[0]==r&&px[1]==g&&px[2]==b);
}
int main(void){
    SDL_setenv("SDL_VIDEODRIVER","offscreen",1);
    assert(SDL_Init(SDL_INIT_VIDEO)==0);
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES)==0);
    assert(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3)==0);
    SDL_Window *w=SDL_CreateWindow("Fast3D shader layouts",0,0,64,48,SDL_WINDOW_OPENGL);
    assert(w);SDL_GLContext ctx=SDL_GL_CreateContext(w);assert(ctx);
    gfx_opengl_init();glViewport(0,0,64,48);
    GLuint fbo,color,depth;
    glGenFramebuffers(1,&fbo);glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glGenRenderbuffers(1,&color);glBindRenderbuffer(GL_RENDERBUFFER,color);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,64,48);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
    glGenRenderbuffers(1,&depth);glBindRenderbuffer(GL_RENDERBUFFER,depth);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,64,48);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glScissor(0,0,64,48);
    struct ShaderProgram *a=gfx_opengl_create_and_load_new_shader(0x00000200);
    assert(a->num_floats==7&&a->vao);
    float red[]={-1,-1,0,1,1,0,0, 1,-1,0,1,1,0,0, 0,1,0,1,1,0,0};
    float green[]={-1,-1,.5f,1,0,1,0, 1,-1,.5f,1,0,1,0, 0,1,.5f,1,0,1,0};
    float uv[]={-1,-1,0,1,0,0, 1,-1,0,1,0,0, 0,1,0,1,0,0};
    gfx_opengl_start_frame();gfx_opengl_draw_triangles(red,21,1);check_pixel(255,0,0);
    gfx_opengl_unload_shader(a);
    struct ShaderProgram *b=gfx_opengl_create_and_load_new_shader(0x00000a00);
    assert(b->num_floats==6&&b->vao&&a->vao!=b->vao);
    GLuint t=gfx_opengl_new_texture();gfx_opengl_select_texture(0,t);
    unsigned char blue[]={0,0,255,255};gfx_opengl_upload_texture(blue,1,1);
    gfx_opengl_set_sampler_parameters(0,false,0,0);
    gfx_opengl_draw_triangles(uv,18,1);check_pixel(0,0,255);
    gfx_opengl_unload_shader(b);gfx_opengl_load_shader(a);
    GLint vao;glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);assert((GLuint)vao==a->vao);
    gfx_opengl_set_depth_test(true);gfx_opengl_set_depth_mask(true);
    gfx_opengl_draw_triangles(red,21,1);check_pixel(255,0,0);
    gfx_opengl_end_frame();check_pixel(255,0,0);
    gfx_opengl_start_frame();gfx_opengl_draw_triangles(green,21,1);check_pixel(0,255,0);
    glDeleteTextures(1,&t);glDeleteRenderbuffers(1,&color);glDeleteRenderbuffers(1,&depth);
    glDeleteFramebuffers(1,&fbo);SDL_GL_DeleteContext(ctx);SDL_DestroyWindow(w);SDL_Quit();
    puts("Prepared SM64 GLES: mixed shader VAO reuse, texture input, transient depth color preservation and next-frame clear passed");
}
