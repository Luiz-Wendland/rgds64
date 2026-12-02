/* Original lightweight single-pass filter; no imported shader code. */
#include "rgds_postfx.h"
#include <stdio.h>

static const char vs[] =
    "#version 300 es\n"
    "out vec2 uv;\n"
    "void main(){\n"
    " vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));\n"
    " uv=p; gl_Position=vec4(p*2.0-1.0,0.0,1.0);\n"
    "}\n";
static const char fs[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D image; uniform vec2 output_size;\n"
    "uniform int mode; uniform float strength;\n"
    "in vec2 uv; out vec4 pixel;\n"
    "void main(){\n"
    " vec3 c=texture(image,uv).rgb;\n"
    // Reference N64 grid; fade when the output is too small to resolve it.
    " vec2 cell=fract(uv*vec2(320.0,240.0));\n"
    " vec2 resolved=clamp(output_size/vec2(320.0,240.0)-1.0,0.0,1.0);\n"
    " float beam=1.0-abs(cell.y*2.0-1.0);\n"
    " float luma=dot(c,vec3(0.299,0.587,0.114));\n"
    " float line=1.0-strength*resolved.y*(1.0-beam)*(1.0-0.35*luma);\n"
    " c*=line;\n"
    " if(mode==2){\n"
    "   float triad=mod(floor(gl_FragCoord.x),3.0);\n"
    "   vec3 stripe=vec3(1.0-step(0.5,abs(triad)),\n"
    "     1.0-step(0.5,abs(triad-1.0)),1.0-step(0.5,abs(triad-2.0)));\n"
    "   c*=mix(vec3(1.0),stripe,strength*0.30*resolved.x);\n"
    " }\n"
    " pixel=vec4(clamp(c,0.0,1.0),1.0);\n"
    "}\n";

static GLuint compile_shader(GLenum type,const char *source)
{
    GLuint shader=glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader,1,&source,NULL);
    glCompileShader(shader);
    GLint ok=0;
    glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (ok) return shader;
    char log[512]={0};
    glGetShaderInfoLog(shader,sizeof log,NULL,log);
    fprintf(stderr,"[rgds-postfx] compile failed: %s\n",log);
    glDeleteShader(shader);
    return 0;
}
void rgds_postfx_destroy(RgdsPostfx *fx)
{
    if (fx->sampler) glDeleteSamplers(1,&fx->sampler);
    if (fx->vao) glDeleteVertexArrays(1,&fx->vao);
    if (fx->program) glDeleteProgram(fx->program);
    *fx=(RgdsPostfx){0};
}
static bool init(RgdsPostfx *fx)
{
    if (fx->attempted) return fx->program!=0;
    fx->attempted=true;
    GLuint v=compile_shader(GL_VERTEX_SHADER,vs), f=compile_shader(GL_FRAGMENT_SHADER,fs);
    if (!v || !f) goto fail;
    fx->program=glCreateProgram();
    if (!fx->program) goto fail;
    glAttachShader(fx->program,v); glAttachShader(fx->program,f);
    glLinkProgram(fx->program);
    GLint ok=0;
    glGetProgramiv(fx->program,GL_LINK_STATUS,&ok);
    if (!ok) {
        char log[512]={0};
        glGetProgramInfoLog(fx->program,sizeof log,NULL,log);
        fprintf(stderr,"[rgds-postfx] link failed: %s\n",log);
        goto fail;
    }
    fx->image=glGetUniformLocation(fx->program,"image");
    fx->output_size=glGetUniformLocation(fx->program,"output_size");
    fx->mode=glGetUniformLocation(fx->program,"mode");
    fx->strength=glGetUniformLocation(fx->program,"strength");
    glGenVertexArrays(1,&fx->vao); glGenSamplers(1,&fx->sampler);
    if (!fx->vao || !fx->sampler || fx->image<0 || fx->output_size<0 ||
        fx->mode<0 || fx->strength<0) goto fail;
    glSamplerParameteri(fx->sampler,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glSamplerParameteri(fx->sampler,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glDeleteShader(v); glDeleteShader(f);
    fprintf(stderr,"[rgds-postfx] GLES3 filter ready\n");
    return true;
fail:
    if (v) glDeleteShader(v);
    if (f) glDeleteShader(f);
    rgds_postfx_destroy(fx);
    fx->attempted=true;
    fputs("[rgds-postfx] disabled; using ordinary blit\n",stderr);
    return false;
}
bool rgds_postfx_draw(RgdsPostfx *fx,GLuint texture,RgdsViewport v,
                     unsigned mode,unsigned strength,bool linear)
{
    if (!fx || !texture || v.w<=0 || v.h<=0 || !mode ||
        mode>=RGDS_FX_COUNT || strength>=RGDS_FX_STRENGTHS || !init(fx))
        return false;
    /* Restore actual GL state, preserving the game's renderer caches. */
    GLint program,vao,active,bound,sampler,vp[4];
    GLboolean mask[4];
    const GLenum caps[]={GL_DEPTH_TEST,GL_STENCIL_TEST,GL_BLEND,GL_CULL_FACE,
        GL_SCISSOR_TEST,GL_RASTERIZER_DISCARD,GL_SAMPLE_ALPHA_TO_COVERAGE,GL_SAMPLE_COVERAGE};
    GLboolean enabled[sizeof caps/sizeof *caps];
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
    glGetIntegerv(GL_VIEWPORT,vp);
    glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
    glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    for (unsigned i=0;i<sizeof caps/sizeof *caps;i++) {
        enabled[i]=glIsEnabled(caps[i]);
        if (enabled[i]) glDisable(caps[i]);
    }
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glViewport(v.x,v.y,v.w,v.h);
    glUseProgram(fx->program); glBindVertexArray(fx->vao);
    glBindTexture(GL_TEXTURE_2D,texture);
    /* Program and sampler belong exclusively to this pass. Their values
     * survive restoring the game's bindings, so unchanged settings require
     * no driver parameter/uniform updates on subsequent frames. */
    const bool first=!fx->settings_valid;
    if(first||fx->linear!=linear){
        const GLint filter=linear?GL_LINEAR:GL_NEAREST;
        glSamplerParameteri(fx->sampler,GL_TEXTURE_MIN_FILTER,filter);
        glSamplerParameteri(fx->sampler,GL_TEXTURE_MAG_FILTER,filter);
        fx->linear=linear;
    }
    glBindSampler(0,fx->sampler);
    if(first)glUniform1i(fx->image,0);
    if(first||fx->last_width!=v.w||fx->last_height!=v.h){
        glUniform2f(fx->output_size,(GLfloat)v.w,(GLfloat)v.h);
        fx->last_width=v.w;fx->last_height=v.h;
    }
    if(first||fx->last_mode!=mode){
        glUniform1i(fx->mode,(GLint)mode);
        fx->last_mode=mode;
    }
    if(first||fx->last_strength!=strength){
        const GLfloat amounts[]={0.22f,0.40f,0.58f};
        glUniform1f(fx->strength,amounts[strength]);
        fx->last_strength=strength;
    }
    fx->settings_valid=true;
    glDrawArrays(GL_TRIANGLES,0,3);
    glBindSampler(0,(GLuint)sampler);
    glBindTexture(GL_TEXTURE_2D,(GLuint)bound);
    glActiveTexture((GLenum)active);
    glBindVertexArray((GLuint)vao); glUseProgram((GLuint)program);
    glViewport(vp[0],vp[1],vp[2],vp[3]);
    glColorMask(mask[0],mask[1],mask[2],mask[3]);
    for (unsigned i=0;i<sizeof caps/sizeof *caps;i++)
        if (enabled[i]) glEnable(caps[i]);
    return true;
}
