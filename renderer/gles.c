#include "rgds64.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>

struct rg64 {
    EGLDisplay display;
    EGLContext context;
    EGLSurface surface;
    GLuint program, vao, vbo, white;
    GLint sampler;
    int width, height;
    size_t capacity;
};
static void err(char *out, size_t n, const char *msg) {
    if (out && n) snprintf(out, n, "%s", msg);
}
static GLuint shader(GLenum type, const char *source, char *out, size_t n) {
    GLuint s = glCreateShader(type);
    if (!s) return 0;
    glShaderSource(s, 1, &source, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(s, sizeof log, NULL, log);
        err(out,n,log); glDeleteShader(s); return 0;
    }
    return s;
}
static int init_gl(rg64 *r, char *out, size_t n) {
    const char *vs = "#version 300 es\nlayout(location=0) in vec4 p;layout(location=1) in vec2 uv;layout(location=2) in vec4 c;out vec2 t;out vec4 shade;void main(){gl_Position=p;t=uv;shade=c;}\n";
    const char *fs = "#version 300 es\nprecision highp float;in vec2 t;in vec4 shade;uniform sampler2D tex;out vec4 frag;void main(){frag=texture(tex,t)*shade;}\n";
    GLuint v=shader(GL_VERTEX_SHADER,vs,out,n);
    if (!v) return 0;
    GLuint f=shader(GL_FRAGMENT_SHADER,fs,out,n);
    if (!f) {glDeleteShader(v);return 0;}
    r->program=glCreateProgram();
    glAttachShader(r->program,v);glAttachShader(r->program,f);
    glLinkProgram(r->program);glDeleteShader(v);glDeleteShader(f);
    GLint ok=0;glGetProgramiv(r->program,GL_LINK_STATUS,&ok);
    if (!ok) {char log[1024];glGetProgramInfoLog(r->program,sizeof log,NULL,log);err(out,n,log);return 0;}
    glUseProgram(r->program);
    r->sampler=glGetUniformLocation(r->program,"tex");
    glUniform1i(r->sampler,0);
    glGenVertexArrays(1,&r->vao);glBindVertexArray(r->vao);
    glGenBuffers(1,&r->vbo);glBindBuffer(GL_ARRAY_BUFFER,r->vbo);
    glVertexAttribPointer(0,4,GL_FLOAT,GL_FALSE,sizeof(rg64_vertex),(void *)offsetof(rg64_vertex,position));
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,sizeof(rg64_vertex),(void *)offsetof(rg64_vertex,uv));
    glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,GL_TRUE,sizeof(rg64_vertex),(void *)offsetof(rg64_vertex,rgba));
    for (GLuint i=0;i<3;i++) glEnableVertexAttribArray(i);
    const uint8_t white[4]={255,255,255,255};
    r->white=rg64_texture_create(r,1,1,white);
    return r->white && glGetError()==GL_NO_ERROR;
}
rg64 *rg64_create(int w,int h,char *out,size_t n) {
    if(w<=0||h<=0){err(out,n,"invalid dimensions");return NULL;}
    rg64 *r=calloc(1,sizeof *r);
    if(!r){err(out,n,"out of memory");return NULL;}
    r->display=EGL_NO_DISPLAY;r->surface=EGL_NO_SURFACE;r->context=EGL_NO_CONTEXT;
    r->width=w;r->height=h;
    r->display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if(r->display==EGL_NO_DISPLAY||!eglInitialize(r->display,NULL,NULL))goto fail;
    if(!eglBindAPI(EGL_OPENGL_ES_API))goto fail;
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_DEPTH_SIZE,24,EGL_NONE};
    EGLConfig config;EGLint count=0;
    if(!eglChooseConfig(r->display,attrs,&config,1,&count)||!count)goto fail;
    const EGLint pb[]={EGL_WIDTH,w,EGL_HEIGHT,h,EGL_NONE};
    r->surface=eglCreatePbufferSurface(r->display,config,pb);
    if(r->surface==EGL_NO_SURFACE)goto fail;
    const EGLint ctx[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    r->context=eglCreateContext(r->display,config,EGL_NO_CONTEXT,ctx);
    if(r->context==EGL_NO_CONTEXT||!eglMakeCurrent(r->display,r->surface,r->surface,r->context))goto fail;
    err(out,n,"GL initialization failed");
    if(!init_gl(r,out,n)){rg64_destroy(r);return NULL;}
    err(out,n,"");return r;
fail:
    if(out&&n)snprintf(out,n,"EGL initialization failed: 0x%x",(unsigned)eglGetError());
    rg64_destroy(r);return NULL;
}
void rg64_destroy(rg64 *r) {
    if(!r)return;
    if(r->display!=EGL_NO_DISPLAY){
        if(r->context!=EGL_NO_CONTEXT&&eglGetCurrentContext()==r->context){
            glDeleteTextures(1,&r->white);glDeleteBuffers(1,&r->vbo);
            glDeleteVertexArrays(1,&r->vao);glDeleteProgram(r->program);
            eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        }
        if(r->context!=EGL_NO_CONTEXT)eglDestroyContext(r->display,r->context);
        if(r->surface!=EGL_NO_SURFACE)eglDestroySurface(r->display,r->surface);
        eglTerminate(r->display);
    }
    free(r);
}
int rg64_begin(rg64 *r,const float rgba[4]){
    if(!r||!rgba)return 0;
    glViewport(0,0,r->width,r->height);glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);glClearDepthf(1.f);glClearColor(rgba[0],rgba[1],rgba[2],rgba[3]);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);return glGetError()==GL_NO_ERROR;
}
uint32_t rg64_texture_create(rg64 *r,int w,int h,const void *rgba){
    if(!r||w<=0||h<=0||!rgba)return 0;
    GLuint t=0;glGenTextures(1,&t);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,t);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    if(glGetError()!=GL_NO_ERROR){glDeleteTextures(1,&t);return 0;}
    return t;
}
void rg64_texture_delete(rg64 *r,uint32_t t){if(r&&t&&t!=r->white){GLuint id=t;glDeleteTextures(1,&id);}}
int rg64_draw(rg64 *r,const rg64_state *s,const rg64_vertex *v,size_t count){
    if(!r||!s||!v||!count||count%3||count>INT_MAX||count>PTRDIFF_MAX/sizeof *v)return 0;
    size_t bytes=count*sizeof *v;
    glUseProgram(r->program);glBindVertexArray(r->vao);glBindBuffer(GL_ARRAY_BUFFER,r->vbo);
    if(bytes>r->capacity){glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)bytes,NULL,GL_STREAM_DRAW);r->capacity=bytes;}
    glBufferSubData(GL_ARRAY_BUFFER,0,(GLsizeiptr)bytes,v);
    if(s->depth_test)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);glDepthMask(s->depth_write?GL_TRUE:GL_FALSE);
    if(s->blend){glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);}else glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,s->texture?s->texture:r->white);
    glDrawArrays(GL_TRIANGLES,0,(GLsizei)count);return glGetError()==GL_NO_ERROR;
}
int rg64_read_rgba(rg64 *r,void *pixels,size_t size){
    if(!r||!pixels||(size_t)r->width>SIZE_MAX/4/(size_t)r->height||size<(size_t)r->width*r->height*4)return 0;
    glReadPixels(0,0,r->width,r->height,GL_RGBA,GL_UNSIGNED_BYTE,pixels);return glGetError()==GL_NO_ERROR;
}
const char *rg64_gpu_name(rg64 *r){return r?(const char *)glGetString(GL_RENDERER):NULL;}
