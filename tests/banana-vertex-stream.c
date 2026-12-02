#include "rgds_vertex_stream.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static GLuint shader(GLenum type,const char *src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);assert(ok);return s;
}
static void render(bool stream,unsigned char *out){
    RgdsVertexStream s={0};
    glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    const float a[]={-1,-1,1,0,0, 0,-1,1,0,0, -1,1,1,0,0};
    const float b[]={0,-1,0,1,0,0, 1,-1,0,1,0,0, 1,1,0,1,0,0};
    const float c[]={-1,1,0,0,1, 0,-1,0,0,1, 0,1,0,0,1};
    const float *data[]={a,b,c};const size_t sizes[]={sizeof a,sizeof b,sizeof c};
    for(unsigned i=0;i<3;i++){
        size_t stride=sizes[i]/3;int first=0;
        if(stream){
            RgdsStreamRange r;assert(rgds_vertex_stream_plan(&s,sizes[i],stride,&r));
            if(r.orphan)glBufferData(GL_ARRAY_BUFFER,RGDS_STREAM_BYTES,NULL,GL_STREAM_DRAW);
            glBufferSubData(GL_ARRAY_BUFFER,r.offset,sizes[i],data[i]);first=r.first;
        }else glBufferData(GL_ARRAY_BUFFER,sizes[i],data[i],GL_STREAM_DRAW);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,stride,0);
        glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,stride,(void *)(2*sizeof(float)));
        glDrawArrays(GL_TRIANGLES,first,3);
    }
    glReadPixels(0,0,64,64,GL_RGBA,GL_UNSIGNED_BYTE,out);assert(glGetError()==GL_NO_ERROR);
}
int main(void){
    RgdsVertexStream p={0};RgdsStreamRange r;
    assert(rgds_vertex_stream_plan(&p,60,20,&r)&&r.orphan&&r.first==0);
    assert(rgds_vertex_stream_plan(&p,72,24,&r)&&!r.orphan&&r.offset==72&&r.first==3);
    p.end=RGDS_STREAM_BYTES-4;
    assert(rgds_vertex_stream_plan(&p,60,20,&r)&&r.orphan&&r.first==0);
    assert(!rgds_vertex_stream_plan(&p,3,0,&r));
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);assert(eglInitialize(d,NULL,NULL));
    assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,0x40,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    EGLConfig cfg;EGLint n;assert(eglChooseConfig(d,ca,&cfg,1,&n)&&n==1);
    EGLint pa[]={EGL_WIDTH,64,EGL_HEIGHT,64,EGL_NONE},ctxa[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLSurface surf=eglCreatePbufferSurface(d,cfg,pa);EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ctxa);
    assert(eglMakeCurrent(d,surf,surf,ctx));glViewport(0,0,64,64);
    GLuint v=shader(GL_VERTEX_SHADER,"#version 300 es\nlayout(location=0) in vec2 p;layout(location=1) in vec3 c;out vec3 col;void main(){gl_Position=vec4(p,0,1);col=c;}");
    GLuint f=shader(GL_FRAGMENT_SHADER,"#version 300 es\nprecision mediump float;in vec3 col;out vec4 pixel;void main(){pixel=vec4(col,1);}");
    GLuint prog=glCreateProgram();glAttachShader(prog,v);glAttachShader(prog,f);glLinkProgram(prog);
    GLint ok;glGetProgramiv(prog,GL_LINK_STATUS,&ok);assert(ok);glUseProgram(prog);
    GLuint vao,vbo;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenBuffers(1,&vbo);glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
    unsigned char a[64*64*4],b[sizeof a];render(false,a);render(true,b);
    assert(!memcmp(a,b,sizeof a));
    glDeleteBuffers(1,&vbo);glDeleteVertexArrays(1,&vao);glDeleteProgram(prog);glDeleteShader(v);glDeleteShader(f);
    eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(d,ctx);eglDestroySurface(d,surf);eglTerminate(d);
    puts("Mixed-stride GLES vertex stream matches donor pixels");
}
