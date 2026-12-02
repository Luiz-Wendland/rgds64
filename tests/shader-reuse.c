/* ROM-free, Linux linker-wrapped GLES calls. The fixture can also be
 * compiled against the pinned baseline, --baseline, for bytewise comparison. */
#include "rgds64.h"
#include <GLES3/gl3.h>
#include <stdio.h>
#include <string.h>

static unsigned vs,fs,links,created,deleted,program_deleted;
static GLenum fail_shader;
static int fail_program,fail_link;
GLuint __real_glCreateShader(GLenum);
void __real_glCompileShader(GLuint);
void __real_glDeleteShader(GLuint);
GLuint __real_glCreateProgram(void);
void __real_glLinkProgram(GLuint);
void __real_glDeleteProgram(GLuint);
GLuint __wrap_glCreateShader(GLenum type){
    if(type==fail_shader){fail_shader=0;return 0;}
    GLuint id=__real_glCreateShader(type);if(id)created++;return id;
}
void __wrap_glCompileShader(GLuint shader){
    GLint type=0;glGetShaderiv(shader,GL_SHADER_TYPE,&type);
    if(type==GL_VERTEX_SHADER)vs++;
    if(type==GL_FRAGMENT_SHADER)fs++;
    __real_glCompileShader(shader);
}
void __wrap_glDeleteShader(GLuint shader){
    if(shader)deleted++;
    __real_glDeleteShader(shader);
}
GLuint __wrap_glCreateProgram(void){
    if(fail_program){fail_program=0;return 0;}
    return __real_glCreateProgram();
}
void __wrap_glLinkProgram(GLuint program){
    links++;
    if(fail_link){fail_link=0;return;} /* new program stays unlinked */
    __real_glLinkProgram(program);
}
void __wrap_glDeleteProgram(GLuint program){
    if(program)program_deleted++;
    __real_glDeleteProgram(program);
}

static rg64_material material(unsigned i){
    rg64_material m={.cycles=1,
        .combine_w0=((i&15u)<<20)|(((i>>4)&31u)<<15)|(15u<<5)|31u,
        .combine_w1=(13u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(3u<<6)|(7u<<3)|3u,
        .primitive={(uint8_t)i,(uint8_t)(255-i),97,255}};
    return m;
}
static const rg64_state state={0};
static const rg64_vertex v[3]={
    {{-1,-1,0,1},{0,0},{255,255,255,255}},
    {{3,-1,0,1},{0,0},{255,255,255,255}},
    {{-1,3,0,1},{0,0},{255,255,255,255}}};
static int frame(rg64 *r,unsigned key,FILE *dump){
    const float clear[4]={0,0,0,0};
    rg64_material m=material(key);
    uint8_t pixels[8*8*4];
    if(!rg64_begin(r,clear)||!rg64_draw_material(r,&state,&m,v,3)||
       !rg64_read_rgba(r,pixels,sizeof pixels))return 0;
    for(unsigned i=0;i<64;i++)if(memcmp(pixels+i*4,m.primitive,4))return 0;
    return !dump||fwrite(pixels,1,sizeof pixels,dump)==sizeof pixels;
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"shader fixture line %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(int argc,char **argv){
    int baseline=argc>1&&!strcmp(argv[1],"--baseline");
    int canonical=argc>1&&!strcmp(argv[1],"--canonical");
    int offset=1+baseline+canonical;
    const char *path=argc>offset?argv[offset]:NULL;
    FILE *dump=path?fopen(path,"wb"):NULL;
    if(path&&!dump)return 1;
    char error[1024];int rc=1;
    rg64 *r=rg64_create(8,8,error,sizeof error);
    if(!r)fprintf(stderr,"%s\n",error);
    CHECK(r);
    for(unsigned i=0;i<80;i++)CHECK(frame(r,i,dump));
    CHECK(frame(r,0,dump)&&frame(r,0,dump));
    CHECK(vs==(baseline?82u:1u)&&fs==(canonical?2u:82u)&&links==(canonical?2u:82u));
    rg64_stats stats;CHECK(rg64_get_stats(r,&stats)&&stats.shader_misses==(canonical?1u:81u)&&stats.shader_hits==(canonical?81u:1u));
    printf("vertex=%u fragment=%u links=%u\n",vs,fs,links);
    if(canonical){
        /* Two-cycle shader keys must still distinguish the first bank.
         * D=primitive versus environment, then D=COMBINED in cycle 1. */
        rg64_material m={.cycles=2,.combine_w0=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9)|(15u<<5)|31u,
            .combine_w1=(15u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(3u<<15)|(7u<<12)|(3u<<9)|(7u<<3),
            .primitive={255,0,0,255},.environment={0,255,0,255}};
        const float clear[4]={0,0,0,0};uint8_t pixels[8*8*4];
        CHECK(rg64_begin(r,clear)&&rg64_draw_material(r,&state,&m,v,3)&&rg64_read_rgba(r,pixels,sizeof pixels));
        CHECK(!memcmp(pixels,m.primitive,4));
        m.combine_w1=(m.combine_w1&~(7u<<15))|(5u<<15);
        CHECK(rg64_begin(r,clear)&&rg64_draw_material(r,&state,&m,v,3)&&rg64_read_rgba(r,pixels,sizeof pixels));
        CHECK(!memcmp(pixels,m.environment,4)&&fs==4u&&links==4u);
    }
    if(!baseline&&!canonical){
        unsigned before=program_deleted;
        rg64_material fresh=material(81);
        fail_link=1;
        CHECK(!rg64_draw_material(r,&state,&fresh,v,3));
        CHECK(program_deleted==before+1); /* failed replacement, not victim */
        unsigned oldvs=vs,oldfs=fs;
        CHECK(frame(r,17,NULL)&&vs==oldvs&&fs==oldfs); /* oldest resident key */
        fail_program=1;before=program_deleted;
        CHECK(!rg64_draw_material(r,&state,&fresh,v,3)&&program_deleted==before);
        fail_shader=GL_FRAGMENT_SHADER;
        CHECK(!rg64_draw_material(r,&state,&fresh,v,3));
        CHECK(frame(r,81,NULL)); /* retries without poisoned cache */
    }
    rg64_destroy(r);r=NULL;CHECK(created==deleted);
    if(!baseline&&!canonical){
        fail_shader=GL_FRAGMENT_SHADER;
        r=rg64_create(8,8,error,sizeof error);CHECK(!r&&created==deleted);
        fail_program=1;
        r=rg64_create(8,8,error,sizeof error);CHECK(!r&&created==deleted);
        fail_link=1;
        r=rg64_create(8,8,error,sizeof error);CHECK(!r&&created==deleted);
        unsigned before=vs;
        r=rg64_create(8,8,error,sizeof error);
        CHECK(r&&frame(r,0,NULL)&&vs==before+1);
        rg64_destroy(r);r=NULL;CHECK(created==deleted);
    }
    rc=0;
done:
    if(r)rg64_destroy(r);
    if(dump&&fclose(dump))rc=1;
    return rc;
}
