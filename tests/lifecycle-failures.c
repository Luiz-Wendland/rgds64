/* Inject one-shot GL failures at the lazy auxiliary initialization and
 * vertex streaming boundaries. No real game data or driver modifications. */
#include "rgds64.h"
#include <GLES3/gl3.h>
#include <stdio.h>
#include <string.h>
static const char *fail_uniform;
static int fail_buffer_gen,fail_upload,fail_context;
static unsigned vs_compiles;
GLint __real_glGetUniformLocation(GLuint,const GLchar *);
void __real_glGenBuffers(GLsizei,GLuint *);
void __real_glCompileShader(GLuint);
GLenum __real_glGetError(void);
GLenum __wrap_glGetError(void){
    if(fail_context){fail_context=0;return 0x0507u;}
    return __real_glGetError();
}
void __wrap_glCompileShader(GLuint shader){
    GLint type=0;glGetShaderiv(shader,GL_SHADER_TYPE,&type);
    if(type==GL_VERTEX_SHADER)vs_compiles++;
    __real_glCompileShader(shader);
}
void __real_glBufferSubData(GLenum,GLintptr,GLsizeiptr,const void *);
GLint __wrap_glGetUniformLocation(GLuint p,const GLchar *name){
    if(fail_uniform&&!strcmp(fail_uniform,name)){
        fail_uniform=NULL;
        glEnable(0xdead); /* inject GL_INVALID_ENUM without calling GL on another context */
        return -1;
    }
    return __real_glGetUniformLocation(p,name);
}
void __wrap_glGenBuffers(GLsizei n,GLuint *ids){
    if(fail_buffer_gen){fail_buffer_gen=0;for(GLsizei i=0;i<n;++i)ids[i]=0;return;}
    __real_glGenBuffers(n,ids);
}
void __wrap_glBufferSubData(GLenum t,GLintptr o,GLsizeiptr n,const void *p){
    if(fail_upload){fail_upload=0;glEnable(0xdead);return;}
    __real_glBufferSubData(t,o,n,p);
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"lifecycle:%d %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    char error[512];rg64 *r=NULL;int rc=1;
    fail_buffer_gen=1;r=rg64_create(8,8,error,sizeof error);CHECK(!r&&!fail_buffer_gen);
    r=rg64_create(8,8,error,sizeof error);CHECK(r);
    rg64 *second=rg64_create(8,8,error,sizeof error);
    if(second){rg64_destroy(second);CHECK(0);}
    const float clear[4]={0,0,0,1};
    const uint8_t red[4]={255,0,0,255};
    uint32_t tex=rg64_texture_create(r,1,1,red);CHECK(tex);
    CHECK(rg64_begin(r,clear));
    rg64_background bg={.width=8,.height=8,.step_s=1024,.step_t=1024,.force_opaque=1};
    fail_uniform="frame";
    CHECK(!rg64_draw_background(r,tex,&bg)&&!fail_uniform);
    unsigned helpers=vs_compiles;
    CHECK(rg64_draw_background(r,tex,&bg)&&vs_compiles==helpers);
    uint8_t pixel[4];CHECK(rg64_read_pixel(r,2,2,pixel)&&!memcmp(pixel,red,4));
    CHECK(rg64_enable_sampled_depth(r));
    uint32_t c=rg64_color_create(r,8,8),d=rg64_depth_create(r,8,8);
    CHECK(c&&d&&rg64_bind_target(r,c,d)&&rg64_begin(r,clear));
    uint32_t z;
    fail_uniform="coord[0]";
    CHECK(!rg64_read_depth18(r,d,2,2,&z)&&!fail_uniform);
    CHECK(rg64_read_depth18(r,d,2,2,&z)&&z==262143u&&vs_compiles==helpers);
    const rg64_vertex v[3]={{{-1,-1,0,1},{0,0},{255,255,255,255}},
        {{3,-1,0,1},{0,0},{255,255,255,255}},{{-1,3,0,1},{0,0},{255,255,255,255}}};
    const rg64_state state={.texture=tex};
    rg64_state invalid=state;invalid.texture=d;
    CHECK(!rg64_draw(r,&invalid,v,3)&&glGetError()==GL_NO_ERROR);
    invalid.texture=0x7fffffffu;
    CHECK(!rg64_draw(r,&invalid,v,3)&&glGetError()==GL_NO_ERROR);
    rg64_material m={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(3u<<6)|(7u<<3)|3u,
        .primitive={255,0,0,255}};
    fail_uniform="prim";
    CHECK(!rg64_draw_material(r,&state,&m,v,3)&&!fail_uniform);
    CHECK(rg64_draw_material(r,&state,&m,v,3)&&rg64_read_pixel(r,2,2,pixel)&&!memcmp(pixel,red,4));
    fail_upload=1;CHECK(!rg64_draw(r,&state,v,3)&&!fail_upload);
    CHECK(!rg64_draw(r,&state,v,3)&&!rg64_begin(r,clear));
    rg64_destroy(r);r=NULL;
    r=rg64_create(8,8,error,sizeof error);CHECK(r&&rg64_begin(r,clear));
    fail_context=1;CHECK(!rg64_clear(r,RG64_CLEAR_COLOR,clear,1.f)&&!fail_context);
    CHECK(!rg64_flush(r)&&!rg64_texture_create(r,1,1,red));
    rg64_destroy(r);r=NULL;
    r=rg64_create(8,8,error,sizeof error);CHECK(r&&rg64_begin(r,clear));
    puts("owned display isolation, partial init rollback, lazy retry and fatal stream failure passed");rc=0;
done:rg64_destroy(r);return rc;
}
