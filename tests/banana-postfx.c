/* Synthetic GLES3 output and state regression, no game or ROM. */
#include <assert.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include "rgds_postfx.h"
#include "rgds_gles_pixel_transfer.h"
static void pixel(int x,int y,unsigned char rgba[4])
{
    glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    assert(glGetError()==GL_NO_ERROR);
}
int main(void)
{
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    assert(d!=EGL_NO_DISPLAY && eglInitialize(d,NULL,NULL));
    assert(eglBindAPI(EGL_OPENGL_ES_API));
    const EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,0x40,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    EGLConfig cfg; EGLint count=0;
    assert(eglChooseConfig(d,ca,&cfg,1,&count) && count==1);
    const EGLint pa[]={EGL_WIDTH,960,EGL_HEIGHT,720,EGL_NONE};
    const EGLint ctxa[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLSurface surf=eglCreatePbufferSurface(d,cfg,pa);
    EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ctxa);
    assert(surf!=EGL_NO_SURFACE && ctx!=EGL_NO_CONTEXT && eglMakeCurrent(d,surf,surf,ctx));
    /* Both transfer guards must restore non-default driver state. */
    GLuint pbo;
    glGenBuffers(1,&pbo);
    for(unsigned pack=0;pack<=1;pack++){
        GLenum target=pack?GL_PIXEL_PACK_BUFFER:GL_PIXEL_UNPACK_BUFFER;
        GLenum binding=pack?GL_PIXEL_PACK_BUFFER_BINDING:GL_PIXEL_UNPACK_BUFFER_BINDING;
        GLenum align=pack?GL_PACK_ALIGNMENT:GL_UNPACK_ALIGNMENT;
        GLenum row=pack?GL_PACK_ROW_LENGTH:GL_UNPACK_ROW_LENGTH;
        GLenum skip=pack?GL_PACK_SKIP_ROWS:GL_UNPACK_SKIP_ROWS;
        GLenum pixel_skip=pack?GL_PACK_SKIP_PIXELS:GL_UNPACK_SKIP_PIXELS;
        glBindBuffer(target,pbo);
        glPixelStorei(align,8);glPixelStorei(row,17);
        glPixelStorei(skip,2);glPixelStorei(pixel_skip,3);
        RgdsPixelTransfer t=rgds_pixel_transfer_begin(pack!=0);
        GLint v;
        glGetIntegerv(binding,&v);assert(v==0);
        glGetIntegerv(align,&v);assert(v==4);
        glGetIntegerv(row,&v);assert(v==0);
        glGetIntegerv(skip,&v);assert(v==0);
        glGetIntegerv(pixel_skip,&v);assert(v==0);
        rgds_pixel_transfer_end(t);
        glGetIntegerv(binding,&v);assert((GLuint)v==pbo);
        glGetIntegerv(align,&v);assert(v==8);
        glGetIntegerv(row,&v);assert(v==17);
        glGetIntegerv(skip,&v);assert(v==2);
        glGetIntegerv(pixel_skip,&v);assert(v==3);
        glBindBuffer(target,0);
        glPixelStorei(align,4);glPixelStorei(row,0);
        glPixelStorei(skip,0);glPixelStorei(pixel_skip,0);
    }
    glDeleteBuffers(1,&pbo);
    assert(glGetError()==GL_NO_ERROR);
    GLuint tex,sentinel,vao,sampler;
    glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
    const unsigned char white[]={255,255,255,255};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,white);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glGenTextures(1,&sentinel); glBindTexture(GL_TEXTURE_2D,sentinel);
    glGenVertexArrays(1,&vao); glBindVertexArray(vao);
    glGenSamplers(1,&sampler); glBindSampler(0,sampler);
    glActiveTexture(GL_TEXTURE1);
    glViewport(7,9,23,29);
    glEnable(GL_SCISSOR_TEST); glScissor(1,2,3,4);
    glEnable(GL_BLEND); glEnable(GL_DEPTH_TEST); glEnable(GL_CULL_FACE);
    glColorMask(GL_FALSE,GL_TRUE,GL_FALSE,GL_TRUE);
    RgdsPostfx fx={0};
    RgdsViewport v={0,0,960,720};
    assert(!rgds_postfx_draw(&fx,tex,v,0,2,false) && !fx.attempted);
    unsigned char a[4],b[4],c[4];
    for (unsigned mode=1;mode<RGDS_FX_COUNT;mode++) {
        assert(rgds_postfx_draw(&fx,tex,v,mode,2,false));
        assert(glGetError()==GL_NO_ERROR);
        GLint value,vp[4]; GLboolean mask[4];
        glGetIntegerv(GL_CURRENT_PROGRAM,&value); assert(value==0);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&value); assert((GLuint)value==vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&value); assert(value==GL_TEXTURE1);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&value); assert((GLuint)value==sentinel);
        glGetIntegerv(GL_SAMPLER_BINDING,&value); assert((GLuint)value==sampler);
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_VIEWPORT,vp); assert(vp[0]==7&&vp[1]==9&&vp[2]==23&&vp[3]==29);
        glGetBooleanv(GL_COLOR_WRITEMASK,mask); assert(!mask[0]&&mask[1]&&!mask[2]&&mask[3]);
        assert(glIsEnabled(GL_SCISSOR_TEST)&&glIsEnabled(GL_BLEND)&&glIsEnabled(GL_DEPTH_TEST)&&glIsEnabled(GL_CULL_FACE));
        pixel(301,300,a); pixel(301,301,b);
        assert(a[0]<b[0]&&a[1]<b[1]);
        if (mode==RGDS_FX_CRT) { pixel(300,301,c); assert(c[0]>c[1]&&b[1]>b[0]); }
    }
    /* Repeated draws, mode, strength, viewport and sampler changes must
     * not reuse stale settings or modify the game's texture parameters. */
    unsigned char before[4],after[4];
    pixel(301,300,before);
    assert(rgds_postfx_draw(&fx,tex,v,RGDS_FX_CRT,2,false));
    pixel(301,300,after);
    for(unsigned i=0;i<4;i++)assert(before[i]==after[i]);
    assert(fx.settings_valid&&fx.last_width==960&&fx.last_height==720);
    assert(rgds_postfx_draw(&fx,tex,v,RGDS_FX_CRT,0,true));
    pixel(301,300,after);
    assert(after[0]>before[0]&&fx.linear&&fx.last_strength==0);
    assert(rgds_postfx_draw(&fx,tex,(RgdsViewport){0,0,320,240},RGDS_FX_SCANLINES,2,false));
    pixel(100,100,after);
    assert(after[0]==255&&after[1]==255&&after[2]==255);
    assert(fx.last_width==320&&fx.last_height==240&&!fx.linear);
    assert(rgds_postfx_draw(&fx,tex,v,RGDS_FX_CRT,2,false));
    pixel(301,300,after);
    for(unsigned i=0;i<4;i++)assert(before[i]==after[i]);
    rgds_postfx_destroy(&fx); assert(!fx.attempted&&!fx.program&&!fx.settings_valid);
    glDeleteTextures(1,&tex); glDeleteTextures(1,&sentinel);
    glDeleteVertexArrays(1,&vao); glDeleteSamplers(1,&sampler);
    assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    eglDestroyContext(d,ctx); eglDestroySurface(d,surf); eglTerminate(d);
    puts("GLES3 retro filters and state restoration passed");
    return 0;
}
