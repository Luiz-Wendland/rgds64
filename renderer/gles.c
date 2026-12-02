#define _POSIX_C_SOURCE 200809L
#include "rgds64.h"
#include "combiner.h"
#include "rdp.h"
#include "gpu-timer.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdatomic.h>

#define PROGRAM_CACHE_SIZE 64
typedef struct {
    uint32_t w0,w1,cycles,modes;
    GLuint program;
    GLint tex0,tex1,prim,envc,lod,plod,alpha_ref,alpha_mode,coverage_alpha,affine_shade,target_height,fog_blend,fog_color,opaque_after_alpha_test;
    GLint transform[2],cm[2],clipwh[2];
    GLint rdp_pos,rdp_uv,rdp_rgba,rdp_hi,rdp_lo,rdp_control,rdp_blend_color;
    uint64_t age;
    unsigned textures;
    int uniforms_valid, last_affine,last_target_height;
    rg64_material last;
} MaterialProgram;

#define BATCH_VERTICES 3072
#define STREAM_VERTICES 32768u
/* Half-open GL framebuffer coordinates, never guest addresses. */
typedef struct {int x0,y0,x1,y1;} CopyRect;
typedef struct Image {
    GLuint id, receiver_dz, coverage;
    int width, height, linear;
    unsigned wrap_s,wrap_t;
    struct Image *next;
} Image;

struct rg64 {
    EGLDisplay display;
    EGLContext context;
    EGLSurface surface;
    int owns_egl,display_initialized,borrowed_claimed;
    struct rg64 *borrowed_next;
    GLuint program, material_vertex_shader, helper_vertex_shader, vao, vbo, white, black;
    GLuint present_program,present_sampler[2],present_vao;
    int present_mode,sampled_depth;
    GLuint depth_probe_program,depth_probe_fbo,depth_probe_color;
    GLuint depth_export_program,depth_export_color;
    GLint depth_export_origin;
    int depth_export_w,depth_export_h;
    GLuint bg_program;
    GLint bg_frame,bg_source,bg_flags,bg_height;
    GLint depth_probe_coord;
    uint64_t shader_age;
    MaterialProgram shaders[PROGRAM_CACHE_SIZE];
    GLint sampler, affine_shade;
    int width, height, surface_width, surface_height;
    size_t capacity, stream_used;
    unsigned char *vertex_shadow;
    struct {size_t offset,bytes;uint64_t fingerprint;} vertex_resident[512];
    uint64_t vertex_reuses,vertex_reused_bytes;
    /* This context is exclusively owned by RGDS64. All mutations of these
     * GL states must go through the helpers below. */
    GLuint current_program, bound_textures[7];
    unsigned active_unit;
    int depth_enabled, depth_write, depth_func, blend_enabled, blend_func_set;
    int basic_affine;
    GLuint target_fbo, copy_read_fbo, copy_draw_fbo;
    Image *colors, *depths, *textures;
    uint32_t active_color, active_depth;
    int scissor_enabled, scissor_box[4];
    rg64_vertex batch[BATCH_VERTICES];
    size_t batch_count;
    rg64_state batch_state;
    rg64_material batch_material;
    int batch_has_material,batch_resident_decal;
    uint32_t decal_scratch,decal_source,blend_scratch;
    CopyRect decal_valid;
    int decal_region,memory_blend_region,coverage_enabled;
    GLuint coverage_snapshot,divider_lut;
    int coverage_width,coverage_height;
    uint64_t rdp_draws,rdp_coverage_blits,rdp_snapshot_pixels;
    uint64_t decal_depth_blits;
    rg64_stats stats;
    rg64_profile profile;
    int profiling, failed, context_lost;
    rg64_gpu_timer gpu_timer;
    int shader_metrics, receiver_dz, decal_direct, texture_batch_safe, canonical_shaders, rdp9;
    unsigned color_quantization;
    int material_memory_blend,strict_decal;
    uint64_t memory_blend_copies,memory_blend_bytes,memory_blend_copy_ns;
    int batch_canonical;
    uint32_t dependency_w0,dependency_w1,dependency_cycles;
    unsigned dependency_mask;
    uint64_t vertex_compiles, fragment_compiles, program_links;
    uint64_t compile_failures, link_failures, vertex_ns, fragment_ns, link_ns;
    uint64_t material_evictions, depth_blits, depth_readbacks, depth_samples;
    uint64_t depth_blit_ns, depth_readback_ns, receiver_dz_blits, receiver_dz_blit_ns;
    uint64_t direct_decal_batches, direct_decal_attach_ns, decal_snapshot_bytes;
    uint64_t texture_creates,texture_updates,texture_deletes,texture_uploaded_bytes;
    uint64_t texture_flush_avoided,scissor_noops,vertex_upload_ns,vertex_uploaded_bytes;
    uint64_t batch_break_state,batch_break_material,batch_break_decal;
};
/* EGL initialization/termination is display-wide, not refcounted per
 * renderer. Standalone create owns the default display exclusively;
 * applications with multiple contexts must use attach_current instead. */
static atomic_int standalone_display;
/* This registry protects ownership, not any GL object or draw state.
 * No lock is held across EGL/GL calls and no lock is taken on the hot path. */
static atomic_flag claim_lock=ATOMIC_FLAG_INIT;
static rg64 *borrowed_renderers;
static void lock_claims(void){while(atomic_flag_test_and_set_explicit(&claim_lock,memory_order_acquire)){}}
static void unlock_claims(void){atomic_flag_clear_explicit(&claim_lock,memory_order_release);}
static int claim_standalone(void){
    lock_claims();
    int ok=!borrowed_renderers&&!atomic_load(&standalone_display);
    if(ok)atomic_store(&standalone_display,1);
    unlock_claims();return ok;
}
static int claim_borrowed(rg64 *r){
    lock_claims();
    int ok=!atomic_load(&standalone_display);
    for(rg64 *p=borrowed_renderers;p&&ok;p=p->borrowed_next)
        if(p->display==r->display&&p->context==r->context)ok=0;
    if(ok){r->borrowed_next=borrowed_renderers;borrowed_renderers=r;r->borrowed_claimed=1;}
    unlock_claims();return ok;
}
static void release_claim(rg64 *r){
    lock_claims();
    if(r->owns_egl)atomic_store(&standalone_display,0);
    if(r->borrowed_claimed){
        rg64 **p=&borrowed_renderers;
        while(*p&&*p!=r)p=&(*p)->borrowed_next;
        if(*p)*p=r->borrowed_next;
    }
    unlock_claims();
}
static int flush_pending(rg64 *r, int reason);
static int tile_equal(const rg64_tile *a,const rg64_tile *b);
static Image *find_image(Image *p,uint32_t id);
/* EGL's current binding is thread-local. Check at GL boundaries, not
 * per triangle. A temporary context switch is recoverable; a reported
 * lost context is not. Old GL names must never be used in a new context. */
static int context_current(const rg64 *r){
    return r&&!r->context_lost&&eglGetCurrentContext()==r->context&&
        eglGetCurrentDisplay()==r->display&&r->context!=EGL_NO_CONTEXT;
}
/* The caller has already verified the current context. */
static int drawable_current(const rg64 *r){
    return eglGetCurrentSurface(EGL_DRAW)==r->surface&&
        eglGetCurrentSurface(EGL_READ)==r->surface;
}
void rg64_abandon_context(rg64 *r){
    if(r){r->context_lost=1;r->failed=1;r->batch_count=0;}
}
static GLenum renderer_error(rg64 *r){
    GLenum error=glGetError();
    /* GL_CONTEXT_LOST_KHR (0x0507) is not defined by every GLES3.0 header. */
    if(error==0x0507u)rg64_abandon_context(r);
    return error;
}
static int gl_ok(rg64 *r,const char *stage){
    GLenum error=renderer_error(r);
    if(error==GL_NO_ERROR)return 1;
    fprintf(stderr,"RGDS64 GL error: stage=%s code=0x%04x\n",stage,(unsigned)error);
    return 0;
}
static void use_program(rg64 *r,GLuint program){
    if(r->current_program!=program){
        glUseProgram(program);r->current_program=program;r->stats.program_binds++;
    }
}
static void activate_unit(rg64 *r,unsigned unit){
    if(r->active_unit!=unit){glActiveTexture(GL_TEXTURE0+unit);r->active_unit=unit;}
}
static void bind_texture(rg64 *r,unsigned unit,GLuint id){
    activate_unit(r,unit);
    if(r->bound_textures[unit]!=id){
        glBindTexture(GL_TEXTURE_2D,id);r->bound_textures[unit]=id;r->stats.texture_binds++;
    }
}
static void sample_texture(rg64 *r,unsigned unit,GLuint id){
    if(r->bound_textures[unit]!=id)bind_texture(r,unit,id);
}
static void delete_texture(rg64 *r,GLuint id){
    glDeleteTextures(1,&id);
    for(unsigned i=0;i<sizeof r->bound_textures/sizeof r->bound_textures[0];++i)if(r->bound_textures[i]==id)r->bound_textures[i]=0;
}
static void depth_mask(rg64 *r,int enabled){
    if(r->depth_write!=enabled){glDepthMask(enabled?GL_TRUE:GL_FALSE);r->depth_write=enabled;}
}
static void apply_draw_state(rg64 *r,const rg64_state *s){
    int depth=!!(s->depth_test||s->depth_write),func=s->depth_test?GL_LEQUAL:GL_ALWAYS;
    int blend=!!s->blend;
    if(r->depth_enabled!=depth){
        if(depth)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);
        r->depth_enabled=depth;
    }
    if(r->depth_func!=func){glDepthFunc((GLenum)func);r->depth_func=func;}
    depth_mask(r,!!s->depth_write);
    if(r->blend_enabled!=blend){
        if(blend)glEnable(GL_BLEND);else glDisable(GL_BLEND);
        r->blend_enabled=blend;
    }
    if(blend&&!r->blend_func_set){
        glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);r->blend_func_set=1;
    }
}
static void uniform1(rg64 *r,GLint loc,GLint value){
    if(loc>=0){glUniform1i(loc,value);r->stats.uniform_updates++;}
}
static void uniform_color(rg64 *r,GLint loc,const uint8_t v[4]){
    if(loc>=0){glUniform4i(loc,v[0],v[1],v[2],v[3]);r->stats.uniform_updates++;}
}
static uint64_t profile_clock(void){
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)!=0)return 0;
    return (uint64_t)ts.tv_sec*1000000000u+(uint64_t)ts.tv_nsec;
}
static uint64_t profile_start(const rg64 *r){return r->profiling?profile_clock():0;}
static uint64_t profile_elapsed(uint64_t start){
    if(!start)return 0;
    uint64_t end=profile_clock();
    return end>=start?end-start:0;
}
int rg64_profile_begin(rg64 *r){
    if(!r||r->failed||r->batch_count)return 0;
    memset(&r->profile,0,sizeof r->profile);r->profiling=1;return 1;
}
int rg64_get_profile(const rg64 *r,rg64_profile *out){
    if(!r||!r->profiling||!out)return 0;
    *out=r->profile;return 1;
}
enum { FLUSH_BOUNDARY, FLUSH_STATE, FLUSH_CAPACITY };
static void err(char *out, size_t n, const char *msg) {
    if (out && n) snprintf(out, n, "%s", msg);
}
static GLuint shader(rg64 *r, GLenum type, const char *source, char *out, size_t n) {
    GLuint s = glCreateShader(type);
    if (!s) {(void)renderer_error(r);if(r->shader_metrics)r->compile_failures++;err(out,n,"glCreateShader failed");return 0;}
    uint64_t started=r->shader_metrics?profile_clock():0;
    glShaderSource(s, 1, &source, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if(r->shader_metrics){
        if(type==GL_VERTEX_SHADER){r->vertex_compiles++;r->vertex_ns+=profile_elapsed(started);}
        else{r->fragment_compiles++;r->fragment_ns+=profile_elapsed(started);}
        if(!ok)r->compile_failures++;
    }
    if (!ok) {
        char log[1024]="shader compilation failed"; glGetShaderInfoLog(s, sizeof log, NULL, log);
        (void)renderer_error(r);err(out,n,log);
        if(!r->context_lost)glDeleteShader(s);
        return 0;
    }
    return s;
}
/* Link without transferring ownership of either shader. The retained
 * material vertex shader belongs to this renderer's context. */
static GLuint link_program(rg64 *r,GLuint v,GLuint f,char *out,size_t n){
    GLuint program=glCreateProgram();
    if(!program){(void)renderer_error(r);if(r->shader_metrics)r->link_failures++;err(out,n,"glCreateProgram failed");return 0;}
    uint64_t started=r->shader_metrics?profile_clock():0;
    glAttachShader(program,v);glAttachShader(program,f);glLinkProgram(program);
    GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);
    if(r->shader_metrics){r->program_links++;r->link_ns+=profile_elapsed(started);if(!ok)r->link_failures++;}
    if(!ok){
        char log[1024]="program link failed";
        glGetProgramInfoLog(program,sizeof log,NULL,log);
        (void)renderer_error(r);err(out,n,log);
        if(!r->context_lost)glDeleteProgram(program);
        return 0;
    }
    glDetachShader(program,v);glDetachShader(program,f);
    return program;
}
static const char *vertex_source = "#version 300 es\nlayout(location=0) in vec4 p;layout(location=1) in vec2 uv;layout(location=2) in vec4 c;out vec2 t;out vec4 shade;uniform highp int affine_shade;void main(){gl_Position=p;t=uv;shade=affine_shade!=0?c*p.w:c;}\n";
static MaterialProgram *material_program(rg64 *r,const rg64_material *m,int resident_decal,unsigned quantization,int memory_blend,int coverage_variant){
    uint32_t w0=m->combine_w0&0xffffffu,w1=m->combine_w1;
    /* One-cycle shader generation never observes the first packed bank.
     * Keep both banks in two-cycle mode; do not canonicalize uniforms or
     * change draw order. This removes only proven dead selector bits. */
    if(r->canonical_shaders&&m->cycles==1){w0&=0x1ffu;w1&=0x0ffc01ffu;}
    unsigned tile_modes=m->tile[0].mode|((unsigned)m->tile[1].mode<<2);
    unsigned modes=tile_modes|((unsigned)resident_decal<<4)|(quantization<<6)|((unsigned)memory_blend<<8)|((unsigned)coverage_variant<<9);
    MaterialProgram *slot=&r->shaders[0];
    for(unsigned i=0;i<PROGRAM_CACHE_SIZE;++i){
        MaterialProgram *p=&r->shaders[i];
        if(p->program&&p->w0==w0&&p->w1==w1&&p->cycles==m->cycles&&p->modes==modes){
            p->age=++r->shader_age;r->stats.shader_hits++;return p;
        }
        if(!p->program||(slot->program&&p->age<slot->age))slot=p;
    }
    r->stats.shader_misses++;
    uint64_t started=profile_start(r);
    rg64_combiner c;
    char fragment[16384],log[1024]="shader compile failed";
    rg64_decode_combiner(&c,w0,w1);
    if(!rg64_combiner_fragment_mode(&c,m->cycles,tile_modes,resident_decal,coverage_variant==2?1:r->rdp9,quantization,memory_blend,r->strict_decal,coverage_variant,fragment,sizeof fragment))return NULL;
    GLuint f=shader(r,GL_FRAGMENT_SHADER,fragment,log,sizeof log);
    if(!f){fprintf(stderr,"rgds64: %s\n",log);return NULL;}
    GLuint program=link_program(r,r->material_vertex_shader,f,log,sizeof log);
    glDeleteShader(f);
    if(!program){fprintf(stderr,"rgds64: %s\n",log);return NULL;}
    /* Commit only after link and sampler initialization succeed. A
     * failed candidate never destroys or poisons a resident LRU entry. */
    MaterialProgram candidate={.w0=w0,.w1=w1,.cycles=m->cycles,.modes=modes,.program=program,
        .textures=rg64_combiner_textures(&c,m->cycles)};
#define LOC(name) candidate.name=glGetUniformLocation(program,#name)
    LOC(tex0);LOC(tex1);LOC(prim);LOC(envc);LOC(lod);LOC(plod);
    LOC(alpha_ref);LOC(alpha_mode);LOC(coverage_alpha);LOC(affine_shade);LOC(target_height);LOC(fog_blend);LOC(fog_color);LOC(opaque_after_alpha_test);
#undef LOC
    candidate.transform[0]=glGetUniformLocation(program,"transform0");
    candidate.transform[1]=glGetUniformLocation(program,"transform1");
    candidate.cm[0]=glGetUniformLocation(program,"cm0");
    candidate.cm[1]=glGetUniformLocation(program,"cm1");
    candidate.clipwh[0]=glGetUniformLocation(program,"clipwh0");
    candidate.clipwh[1]=glGetUniformLocation(program,"clipwh1");
    use_program(r,program);uniform1(r,candidate.tex0,0);uniform1(r,candidate.tex1,1);
    if(resident_decal==RG64_DEPTH_RESIDENT||resident_decal==RG64_DEPTH_RECEIVER_DECAL)
        uniform1(r,glGetUniformLocation(program,"resident_z"),2);
    if(resident_decal==RG64_DEPTH_RECEIVER_DECAL)
        uniform1(r,glGetUniformLocation(program,"resident_dz"),3);
    if(memory_blend||coverage_variant==2)uniform1(r,glGetUniformLocation(program,"memory_color"),4);
    if(coverage_variant==2){
        uniform1(r,glGetUniformLocation(program,"resident_z"),2);
        uniform1(r,glGetUniformLocation(program,"resident_dz"),3);
        uniform1(r,glGetUniformLocation(program,"memory_coverage"),5);
        uniform1(r,glGetUniformLocation(program,"divider_lut"),6);
        candidate.rdp_pos=glGetUniformLocation(program,"rdp_pos[0]");
        candidate.rdp_uv=glGetUniformLocation(program,"rdp_uv[0]");
        candidate.rdp_rgba=glGetUniformLocation(program,"rdp_rgba[0]");
        candidate.rdp_hi=glGetUniformLocation(program,"rdp_hi");
        candidate.rdp_lo=glGetUniformLocation(program,"rdp_lo");
        candidate.rdp_control=glGetUniformLocation(program,"rdp_control");
        candidate.rdp_blend_color=glGetUniformLocation(program,"rdp_blend_color");
    }
    if(!gl_ok(r,"initialize material program")){
        use_program(r,0);glDeleteProgram(program);return NULL;
    }
    if(slot->program){
        if(r->profiling)r->profile.shader_evictions++;
        if(r->shader_metrics)r->material_evictions++;
        glDeleteProgram(slot->program);
    }
    candidate.age=++r->shader_age;*slot=candidate;
    if(r->profiling){r->profile.shader_builds++;r->profile.shader_build_ns+=profile_elapsed(started);}
    return slot;
}
static int init_gl(rg64 *r, char *out, size_t n) {
    const char *fs = "#version 300 es\nprecision highp float;in vec2 t;in vec4 shade;uniform sampler2D tex;uniform highp int affine_shade;out vec4 frag;void main(){frag=texture(tex,t)*(affine_shade!=0?shade*gl_FragCoord.w:shade);}\n";
    /* The experimental basic shader also writes an independent DZ code.
     * Output 1 is discarded whenever no auxiliary attachment is active. */
    if(r->receiver_dz)fs="#version 300 es\nprecision highp float;precision highp int;"
        "in vec2 t;in vec4 shade;uniform sampler2D tex;uniform highp int affine_shade;"
        "layout(location=0) out vec4 frag;layout(location=1) out vec4 receiver_dz;\n"
        RG64_RECEIVER_DZ_GLSL
        "void main(){frag=texture(tex,t)*(affine_shade!=0?shade*gl_FragCoord.w:shade);"
        "receiver_dz=vec4(float(receiver_code(gl_FragCoord.z*262143.0))/16.0,0.0,0.0,1.0);}\n";
    if(r->coverage_enabled)fs="#version 300 es\nprecision highp float;precision highp int;"
        "in vec2 t;in vec4 shade;uniform sampler2D tex;uniform highp int affine_shade;"
        "layout(location=0) out vec4 frag;layout(location=1) out vec4 receiver_dz;"
        "layout(location=2) out vec4 coverage_out;\n" RG64_RECEIVER_DZ_GLSL
        "void main(){frag=texture(tex,t)*(affine_shade!=0?shade*gl_FragCoord.w:shade);"
        "receiver_dz=vec4(float(receiver_code(gl_FragCoord.z*262143.0))/16.0,0.0,0.0,1.0);"
        "coverage_out=vec4(0.0,0.0,0.0,1.0);}\n";
    r->material_vertex_shader=shader(r,GL_VERTEX_SHADER,vertex_source,out,n);
    if(!r->material_vertex_shader)return 0;
    GLuint f=shader(r,GL_FRAGMENT_SHADER,fs,out,n);
    if(!f)return 0;
    r->program=link_program(r,r->material_vertex_shader,f,out,n);
    glDeleteShader(f);
    if(!r->program)return 0;
    use_program(r,r->program);
    r->sampler=glGetUniformLocation(r->program,"tex");
    r->affine_shade=glGetUniformLocation(r->program,"affine_shade");
    uniform1(r,r->sampler,0);
    glGenVertexArrays(1,&r->vao);glBindVertexArray(r->vao);
    glGenBuffers(1,&r->vbo);glBindBuffer(GL_ARRAY_BUFFER,r->vbo);
    if(!gl_ok(r,"initialize vertex objects")||!r->vao||!r->vbo)return 0;
    const char *reuse=getenv("RG64_VERTEX_RESIDENT");
    if(reuse&&!strcmp(reuse,"1"))r->vertex_shadow=malloc(STREAM_VERTICES*sizeof(rg64_vertex));
    glVertexAttribPointer(0,4,GL_FLOAT,GL_FALSE,sizeof(rg64_vertex),(void *)offsetof(rg64_vertex,position));
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,sizeof(rg64_vertex),(void *)offsetof(rg64_vertex,uv));
    glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,GL_TRUE,sizeof(rg64_vertex),(void *)offsetof(rg64_vertex,rgba));
    for (GLuint i=0;i<3;i++) glEnableVertexAttribArray(i);
    const uint8_t white[4]={255,255,255,255};
    r->white=rg64_texture_create(r,1,1,white);
    const uint8_t black[4]={0,0,0,0};
    r->black=rg64_texture_create(r,1,1,black);
    glGenFramebuffers(1,&r->target_fbo);
    glGenFramebuffers(1,&r->copy_read_fbo);
    glGenFramebuffers(1,&r->copy_draw_fbo);
    if(!(r->white && r->black && r->target_fbo && r->copy_read_fbo &&
           r->copy_draw_fbo && renderer_error(r)==GL_NO_ERROR))return 0;
    if(r->gpu_timer.requested){
        int ok=rg64_gpu_timer_init(&r->gpu_timer);
        if(renderer_error(r)!=GL_NO_ERROR||!ok){
            err(out,n,"GPU timer initialization failed (disable RG64_GPU_TIMERS)");return 0;
        }
    }
    return 1;
}
static rg64 *allocate_renderer(int w,int h,char *out,size_t n){
    if(w<=0||h<=0){err(out,n,"invalid dimensions");return NULL;}
    rg64 *r=calloc(1,sizeof *r);
    if(!r){err(out,n,"out of memory");return NULL;}
    const char *metrics=getenv("RG64_RENDERER_METRICS");
    r->shader_metrics=metrics&&strcmp(metrics,"1")==0;
    const char *gpu_timer=getenv("RG64_GPU_TIMERS");
    r->gpu_timer.requested=gpu_timer&&!strcmp(gpu_timer,"1");
    const char *receiver=getenv("RG64_RECEIVER_DZ");
    const char *coverage=getenv("RG64_RDP_COVERAGE");
    r->coverage_enabled=coverage&&!strcmp(coverage,"1");
    r->receiver_dz=r->coverage_enabled||(receiver&&strcmp(receiver,"1")==0);
    const char *strict=getenv("RG64_RECEIVER_DZ_STRICT");
    r->strict_decal=r->receiver_dz&&strict&&!strcmp(strict,"1");
    const char *direct=getenv("RG64_DECAL_DIRECT");
    r->decal_direct=direct&&strcmp(direct,"1")==0;
    const char *region=getenv("RG64_DECAL_REGION");
    r->decal_region=region&&!strcmp(region,"1");
    const char *blend_region=getenv("RG64_MEMORY_BLEND_REGION");
    r->memory_blend_region=blend_region&&!strcmp(blend_region,"1");
    const char *safe=getenv("RG64_TEXTURE_BATCH_SAFE");
    r->texture_batch_safe=safe&&!strcmp(safe,"1");
    const char *canonical=getenv("RG64_SHADER_CANONICAL");
    r->canonical_shaders=canonical&&!strcmp(canonical,"1");
    const char *batch=getenv("RG64_BATCH_CANONICAL");
    r->batch_canonical=batch&&!strcmp(batch,"1");
    const char *rdp9=getenv("RG64_COMBINER_RDP9");
    r->rdp9=rdp9&&!strcmp(rdp9,"1");
    if(r->receiver_dz||r->decal_direct)
        fprintf(stderr,"[rg64-decal-config] receiver_dz=%d direct=%d strict=%d\n",r->receiver_dz,r->decal_direct,r->strict_decal);
    r->display=EGL_NO_DISPLAY;r->surface=EGL_NO_SURFACE;r->context=EGL_NO_CONTEXT;
    r->width=r->surface_width=w;r->height=r->surface_height=h;
    r->depth_enabled=r->depth_write=r->depth_func=r->blend_enabled=r->basic_affine=-1;
    return r;
}
rg64 *rg64_create(int w,int h,char *out,size_t n) {
    if(eglGetCurrentContext()!=EGL_NO_CONTEXT){
        err(out,n,"standalone renderer would replace current EGL context");return NULL;
    }
    rg64 *r=allocate_renderer(w,h,out,n);
    if(!r)return NULL;
    if(!claim_standalone()){
        err(out,n,"standalone renderer conflicts with an existing EGL owner");free(r);return NULL;
    }
    r->owns_egl=1;
    r->display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if(r->display==EGL_NO_DISPLAY||!eglInitialize(r->display,NULL,NULL))goto fail;
    r->display_initialized=1;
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
rg64 *rg64_attach_current(int w,int h,char *out,size_t n){
    if(atomic_load(&standalone_display)){
        err(out,n,"standalone EGL display is exclusively owned");return NULL;
    }
    rg64 *r=allocate_renderer(w,h,out,n);
    if(!r)return NULL;
    r->display=eglGetCurrentDisplay();r->context=eglGetCurrentContext();
    r->surface=eglGetCurrentSurface(EGL_DRAW);
    if(r->display==EGL_NO_DISPLAY||r->context==EGL_NO_CONTEXT||
       r->surface==EGL_NO_SURFACE||eglGetCurrentSurface(EGL_READ)!=r->surface){
        err(out,n,"current EGL draw/read surface required");free(r);return NULL;
    }
    const char *version=(const char *)glGetString(GL_VERSION);
    GLint major=0;
    if(!version||strncmp(version,"OpenGL ES ",10)!=0){
        err(out,n,"current GLES context required");free(r);return NULL;
    }
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    if(major<3){err(out,n,"GLES3 required");free(r);return NULL;}
    if(!claim_borrowed(r)){
        err(out,n,"EGL context already claimed or standalone renderer active");free(r);return NULL;
    }
    /* Fresh dedicated context required; establish tracked binding/state
       defaults and remove platform setup state before renderer initialization. */
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    for(unsigned unit=0;unit<sizeof r->bound_textures/sizeof r->bound_textures[0];++unit){
        glActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,0);glBindSampler(unit,0);
    }
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_SCISSOR_TEST);glDisable(GL_DITHER);glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);glDisable(GL_RASTERIZER_DISCARD);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthRangef(0.f,1.f);
    glBlendEquation(GL_FUNC_ADD);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,0);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_PACK_ALIGNMENT,4);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    glPixelStorei(GL_PACK_ROW_LENGTH,0);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glPixelStorei(GL_PACK_SKIP_PIXELS,0);glPixelStorei(GL_PACK_SKIP_ROWS,0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glViewport(0,0,w,h);
    err(out,n,"GL initialization failed");
    if(renderer_error(r)!=GL_NO_ERROR||!init_gl(r,out,n)){rg64_destroy(r);return NULL;}
    err(out,n,"");return r;
}
int rg64_resize_drawable(rg64 *r,int w,int h){
    if(!context_current(r)||r->failed||r->owns_egl||w<=0||h<=0)return 0;
    EGLSurface current=eglGetCurrentSurface(EGL_DRAW);
    if(current==EGL_NO_SURFACE||eglGetCurrentSurface(EGL_READ)!=current)return 0;
    if(current==r->surface&&w==r->surface_width&&h==r->surface_height)return 1;
    /* The queued default-target pixels belong to the old drawable and
     * dimensions. Do not silently replay them on the replacement. */
    if(!r->active_color&&r->batch_count){
        fprintf(stderr,"RGDS64 drawable: flush default target before replacing surface/size\n");return 0;
    }
    /* With no default-target work pending, adopt a new drawable before
     * any further GL calls. Offscreen draws may safely flush here. */
    if((r->active_color||r->batch_count)&&!rg64_flush(r))return 0;
    if(current!=r->surface)
        fprintf(stderr,"RGDS64 drawable: EGL surface replaced, same context\n");
    r->surface=current;r->surface_width=w;r->surface_height=h;
    if(!r->active_color){
        r->width=w;r->height=h;
        glViewport(0,0,w,h);glDisable(GL_SCISSOR_TEST);r->scissor_enabled=0;
    }
    return gl_ok(r,"refresh drawable");
}
int rg64_refresh_drawable(rg64 *r,int *w,int *h){
    if(!context_current(r)||r->failed||!w||!h||r->owns_egl){
        fprintf(stderr,"RGDS64 drawable: original EGL context/display not current\n");return 0;
    }
    EGLSurface current=eglGetCurrentSurface(EGL_DRAW);
    EGLint width=0,height=0;
    if(current==EGL_NO_SURFACE||eglGetCurrentSurface(EGL_READ)!=current||
       !eglQuerySurface(r->display,current,EGL_WIDTH,&width)||
       !eglQuerySurface(r->display,current,EGL_HEIGHT,&height)||width<=0||height<=0){
        EGLint error=eglGetError();
        if(error==EGL_CONTEXT_LOST)rg64_abandon_context(r);
        fprintf(stderr,"RGDS64 drawable: EGL surface query failed 0x%x\n",(unsigned)error);return 0;
    }
    if(!rg64_resize_drawable(r,width,height))return 0;
    *w=width;*h=height;return 1;
}
static void free_images(Image *p,int depth,int destroy_gl){
    while(p){
        Image *next=p->next;
        if(destroy_gl){
            if(depth)glDeleteRenderbuffers(1,&p->id);
            else glDeleteTextures(1,&p->id);
            if(p->receiver_dz)glDeleteTextures(1,&p->receiver_dz);
            if(p->coverage)glDeleteTextures(1,&p->coverage);
        }
        free(p);p=next;
    }
}
void rg64_destroy(rg64 *r) {
    if(!r)return;
    if(r->display!=EGL_NO_DISPLAY){
        if(context_current(r)){
            rg64_gpu_timer_destroy(&r->gpu_timer,1);
            glDeleteFramebuffers(1,&r->target_fbo);
            glDeleteFramebuffers(1,&r->copy_read_fbo);
            glDeleteFramebuffers(1,&r->copy_draw_fbo);
            free_images(r->colors,0,1);r->colors=NULL;
            free_images(r->depths,!r->sampled_depth,1);r->depths=NULL;
            free_images(r->textures,0,1);r->textures=NULL;
            glUseProgram(0);
            glDeleteProgram(r->present_program);
            glDeleteProgram(r->depth_probe_program);
            glDeleteProgram(r->depth_export_program);
            glDeleteProgram(r->bg_program);
            glDeleteFramebuffers(1,&r->depth_probe_fbo);
            glDeleteTextures(1,&r->depth_probe_color);
            glDeleteTextures(1,&r->depth_export_color);
            glDeleteTextures(1,&r->coverage_snapshot);
            glDeleteTextures(1,&r->divider_lut);
            glDeleteSamplers(2,r->present_sampler);
            glDeleteVertexArrays(1,&r->present_vao);
            for(unsigned i=0;i<PROGRAM_CACHE_SIZE;++i)if(r->shaders[i].program)glDeleteProgram(r->shaders[i].program);
            glDeleteBuffers(1,&r->vbo);
            glDeleteVertexArrays(1,&r->vao);glDeleteProgram(r->program);
            if(r->material_vertex_shader)glDeleteShader(r->material_vertex_shader);
            if(r->helper_vertex_shader)glDeleteShader(r->helper_vertex_shader);
            if(r->owns_egl)eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        }
        if(!r->owns_egl&&!r->context_lost&&!context_current(r)&&r->borrowed_claimed)
            fprintf(stderr,"RGDS64 destroy: borrowed context not current; EGL owner must destroy it to reclaim GL objects\n");
        if(r->owns_egl&&r->display_initialized){
            if(r->context!=EGL_NO_CONTEXT&&eglGetCurrentContext()==r->context)
                eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(r->context!=EGL_NO_CONTEXT)eglDestroyContext(r->display,r->context);
            if(r->surface!=EGL_NO_SURFACE)eglDestroySurface(r->display,r->surface);
            eglTerminate(r->display);
        }
    }
    release_claim(r);
    rg64_gpu_timer_report(&r->gpu_timer);
    free_images(r->colors,0,0);free_images(r->depths,1,0);free_images(r->textures,0,0);
    if(r->shader_metrics){
        fprintf(stderr,"[rg64-renderer-metrics] vertex_compiles=%llu fragment_compiles=%llu program_links=%llu compile_failures=%llu link_failures=%llu vertex_ns=%llu fragment_ns=%llu link_ns=%llu cache_hits=%llu cache_misses=%llu evictions=%llu depth_blits=%llu depth_readbacks=%llu depth_samples=%llu depth_blit_ns=%llu depth_readback_ns=%llu receiver_dz_blits=%llu receiver_dz_blit_ns=%llu direct_decal_batches=%llu direct_decal_attach_ns=%llu decal_snapshot_bytes=%llu\n",
            (unsigned long long)r->vertex_compiles,(unsigned long long)r->fragment_compiles,
            (unsigned long long)r->program_links,(unsigned long long)r->compile_failures,
            (unsigned long long)r->link_failures,(unsigned long long)r->vertex_ns,
            (unsigned long long)r->fragment_ns,(unsigned long long)r->link_ns,
            (unsigned long long)r->stats.shader_hits,(unsigned long long)r->stats.shader_misses,
            (unsigned long long)r->material_evictions,(unsigned long long)r->depth_blits,
            (unsigned long long)r->depth_readbacks,(unsigned long long)r->depth_samples,
            (unsigned long long)r->depth_blit_ns,(unsigned long long)r->depth_readback_ns,
            (unsigned long long)r->receiver_dz_blits,(unsigned long long)r->receiver_dz_blit_ns,
            (unsigned long long)r->direct_decal_batches,(unsigned long long)r->direct_decal_attach_ns,
            (unsigned long long)r->decal_snapshot_bytes);
        fprintf(stderr,"[rg64-memory-blend] copies=%llu logical_rgba_bytes=%llu copy_wall_ns=%llu\n",
            (unsigned long long)r->memory_blend_copies,(unsigned long long)r->memory_blend_bytes,
            (unsigned long long)r->memory_blend_copy_ns);
        if(r->coverage_enabled)fprintf(stderr,"[rg64-rdp-raster] draws=%llu coverage_blits=%llu snapshot_pixels=%llu\n",
            (unsigned long long)r->rdp_draws,(unsigned long long)r->rdp_coverage_blits,
            (unsigned long long)r->rdp_snapshot_pixels);
        fprintf(stderr,"[rg64-resource-metrics] texture_create=%llu texture_update=%llu texture_delete=%llu texture_bytes=%llu texture_flush_avoided=%llu scissor_noops=%llu vertex_upload_ns=%llu vertex_bytes=%llu batch_break_state=%llu batch_break_material=%llu batch_break_decal=%llu\n",
            (unsigned long long)r->texture_creates,(unsigned long long)r->texture_updates,
            (unsigned long long)r->texture_deletes,(unsigned long long)r->texture_uploaded_bytes,
            (unsigned long long)r->texture_flush_avoided,(unsigned long long)r->scissor_noops,
            (unsigned long long)r->vertex_upload_ns,(unsigned long long)r->vertex_uploaded_bytes,
            (unsigned long long)r->batch_break_state,(unsigned long long)r->batch_break_material,
            (unsigned long long)r->batch_break_decal);
    }
    if(r->vertex_shadow)fprintf(stderr,"[rg64-vertex-resident] reused_batches=%llu avoided_upload_bytes=%llu\n",(unsigned long long)r->vertex_reuses,(unsigned long long)r->vertex_reused_bytes);
    free(r->vertex_shadow);free(r);
}
/* Clear only metadata: color and Z are separate and must be untouched.
 * Preserve the active target, and respect scissor for depth clears. */
static int clear_receiver_dz(rg64 *r,GLuint texture,int full){
    if(!texture)return 1;
    const GLenum color=GL_COLOR_ATTACHMENT0;
    const GLfloat unknown[4]={0,0,0,0};
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,r->copy_draw_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
    glDrawBuffers(1,&color);
    int ok=glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if(full)glDisable(GL_SCISSOR_TEST);
    if(ok)glClearBufferfv(GL_COLOR,0,unknown);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(full&&r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    int valid=gl_ok(r,"clear receiver DZ");return ok&&valid;
}
int rg64_clear(rg64 *r,unsigned mask,const float rgba[4],float depth){
    if(!r||!mask||(mask&~3u)||((mask&RG64_CLEAR_COLOR)&&!rgba)||
       ((mask&RG64_CLEAR_DEPTH)&&(!isfinite(depth)||depth<0.f||depth>1.f||
          (r->active_color&&!r->active_depth))))return 0;
    if(!rg64_flush(r))return 0;
    uint64_t started=profile_start(r);
    GLbitfield bits=0;
    if(mask&RG64_CLEAR_COLOR){
        glClearColor(rgba[0],rgba[1],rgba[2],rgba[3]);bits|=GL_COLOR_BUFFER_BIT;
    }
    if(mask&RG64_CLEAR_DEPTH){
        if(r->active_depth==r->decal_source||r->active_depth==r->decal_scratch)r->decal_source=0;
        depth_mask(r,1);glClearDepthf(depth);bits|=GL_DEPTH_BUFFER_BIT;
    }
    glClear(bits);int ok=renderer_error(r)==GL_NO_ERROR;
    if(ok&&r->receiver_dz&&(mask&RG64_CLEAR_DEPTH)&&r->active_depth){
        Image *d=find_image(r->depths,r->active_depth);
        ok=d&&clear_receiver_dz(r,d->receiver_dz,0);
    }
    if(ok&&r->coverage_enabled&&(mask&RG64_CLEAR_COLOR)&&r->active_color){
        Image *c=find_image(r->colors,r->active_color);
        if(c&&c->coverage)ok=clear_receiver_dz(r,c->coverage,0);
    }
    if(!ok)r->failed=1;
    if(r->profiling)r->profile.clear_ns+=profile_elapsed(started);
    return ok;
}
int rg64_begin(rg64 *r,const float rgba[4]){
    if(!r||!rgba||!rg64_flush(r))return 0;
    glViewport(0,0,r->width,r->height);glDisable(GL_SCISSOR_TEST);glDisable(GL_DITHER);
    r->scissor_enabled=0;
    return rg64_clear(r,RG64_CLEAR_COLOR|((!r->active_color||r->active_depth)?RG64_CLEAR_DEPTH:0),rgba,1.f);
}
int rg64_scissor(rg64 *r,int x,int y,int w,int h){
    if(!r||r->failed||x<0||y<0||w<0||h<0||x>r->width||y>r->height||
       w>r->width-x||h>r->height-y)return 0;
    const int box[4]={x,y,w,h};
    if(r->texture_batch_safe&&r->scissor_enabled&&!memcmp(box,r->scissor_box,sizeof box)){
        if(!context_current(r)||(!r->active_color&&!drawable_current(r)))return 0;
        if(r->shader_metrics)r->scissor_noops++;
        return 1;
    }
    if(!rg64_flush(r))return 0;
    glEnable(GL_SCISSOR_TEST);glScissor(x,r->height-y-h,w,h);
    if(!gl_ok(r,"scissor")){r->failed=1;return 0;}
    r->scissor_enabled=1;memcpy(r->scissor_box,box,sizeof box);
    return 1;
}
static GLuint alloc_texture(rg64 *r,int w,int h,const void *rgba){
    if(!context_current(r)||r->failed||w<=0||h<=0)return 0;
    GLuint t=0;glGenTextures(1,&t);if(!t)return 0;bind_texture(r,0,t);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    if(renderer_error(r)!=GL_NO_ERROR){delete_texture(r,t);return 0;}
    return t;
}

uint32_t rg64_texture_create(rg64 *r,int w,int h,const void *rgba){
    if(!r||!rgba)return 0;
    uint64_t started=profile_start(r);
    Image *entry=calloc(1,sizeof *entry);
    if(!entry)return 0;
    uint32_t id=alloc_texture(r,w,h,rgba);
    if(!id){free(entry);return 0;}
    entry->id=id;entry->width=w;entry->height=h;
    entry->next=r->textures;r->textures=entry;
    if(r->shader_metrics){r->texture_creates++;r->texture_uploaded_bytes+=(uint64_t)w*h*4u;}
    if(r->profiling){
        r->profile.texture_creates++;
        r->profile.texture_bytes+=(uint64_t)w*(uint64_t)h*4u;
        r->profile.texture_create_ns+=profile_elapsed(started);
    }
    return id;
}
static Image *find_image(Image *p,uint32_t id){
    for(;p;p=p->next)if(p->id==id)return p;
    return NULL;
}
/* A pending batch owns a copy of both texture IDs. Ordinary texture
 * mutation may bypass that batch only if neither ID references it.
 * Targets, snapshots and presentation retain their existing boundaries. */
static int texture_barrier(rg64 *r,uint32_t id){
    if(!context_current(r)||r->failed)return 0;
    if(!r->texture_batch_safe)return rg64_flush(r);
    if(r->batch_count&&(r->batch_state.texture==id||
       (r->batch_has_material&&r->batch_material.texture1==id)))return rg64_flush(r);
    if(r->batch_count&&r->shader_metrics)r->texture_flush_avoided++;
    return 1;
}
int rg64_texture_upload(rg64 *r,uint32_t id,int w,int h,const void *rgba){
    Image *im=r?find_image(r->textures,id):NULL;
    if(!im||!rgba||im->width!=w||im->height!=h||!texture_barrier(r,id))return 0;
    uint64_t started=profile_start(r);
    bind_texture(r,0,id);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    if(r->profiling){
        r->profile.texture_bytes+=(uint64_t)w*h*4u;
        r->profile.texture_create_ns+=profile_elapsed(started);
    }
    int ok=gl_ok(r,"texture update");
    if(ok&&r->shader_metrics){r->texture_updates++;r->texture_uploaded_bytes+=(uint64_t)w*h*4u;}
    return ok;
}
int rg64_texture_sampling(rg64 *r,uint32_t id,int linear,unsigned wrap_s,unsigned wrap_t){
    Image *im=r?find_image(r->textures,id):NULL;
    if(!im||r->failed||(linear!=0&&linear!=1)||wrap_s>RG64_WRAP_MIRROR||wrap_t>RG64_WRAP_MIRROR)return 0;
    if(im->linear==linear&&im->wrap_s==wrap_s&&im->wrap_t==wrap_t)return context_current(r);
    if(!texture_barrier(r,id))return 0;
    const GLint wrap[]={GL_CLAMP_TO_EDGE,GL_REPEAT,GL_MIRRORED_REPEAT};
    bind_texture(r,0,id);
    if(im->linear!=linear){
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
    }
    if(im->wrap_s!=wrap_s)glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap[wrap_s]);
    if(im->wrap_t!=wrap_t)glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap[wrap_t]);
    if(!gl_ok(r,"texture sampling")){r->failed=1;return 0;}
    im->linear=linear;im->wrap_s=wrap_s;im->wrap_t=wrap_t;return 1;
}
int rg64_texture_delete(rg64 *r,uint32_t t){
    if(!r||!t||t==r->white||t==r->black||!texture_barrier(r,t))return 0;
    Image **p=&r->textures;
    while(*p&&(*p)->id!=t)p=&(*p)->next;
    if(!*p)return 0;
    Image *gone=*p;*p=gone->next;
    delete_texture(r,t);free(gone);int ok=renderer_error(r)==GL_NO_ERROR;
    if(ok&&r->shader_metrics)r->texture_deletes++;
    return ok;
}
/* GLES3 core color-renderable R8; one byte per pixel of auxiliary metadata.
 * Use RGBA fragment outputs with alpha one (also when the visible draw blends). */
static GLuint alloc_receiver_dz(rg64 *r,int w,int h){
    GLuint id=0;glGenTextures(1,&id);if(!id)return 0;
    bind_texture(r,0,id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R8,w,h,0,GL_RED,GL_UNSIGNED_BYTE,NULL);
    if(!gl_ok(r,"allocate receiver DZ")){delete_texture(r,id);return 0;}
    return id;
}
static uint32_t add_image(rg64 *r,int w,int h,int depth){
    if(!context_current(r)||r->failed||w<=0||h<=0)return 0;
    uint64_t started=profile_start(r);
    Image *p=calloc(1,sizeof *p);if(!p)return 0;
    if(depth&&r->sampled_depth){
        glGenTextures(1,&p->id);
        if(p->id){
            bind_texture(r,0,p->id);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_NONE);
            glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,w,h,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,NULL);
            if(!gl_ok(r,"sampled depth allocation")){delete_texture(r,p->id);p->id=0;}
        }
    }else if(depth){
        glGenRenderbuffers(1,&p->id);glBindRenderbuffer(GL_RENDERBUFFER,p->id);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,w,h);
        if(renderer_error(r)!=GL_NO_ERROR){glDeleteRenderbuffers(1,&p->id);p->id=0;}
    }else p->id=alloc_texture(r,w,h,NULL);
    if(!p->id){free(p);return 0;}
    if(depth&&r->sampled_depth&&r->receiver_dz){
        p->receiver_dz=alloc_receiver_dz(r,w,h);
        if(!p->receiver_dz||!clear_receiver_dz(r,p->receiver_dz,1)){
            if(p->receiver_dz)delete_texture(r,p->receiver_dz);
            delete_texture(r,p->id);free(p);return 0;
        }
    }
    Image **head=depth?&r->depths:&r->colors;
    p->width=w;p->height=h;p->next=*head;*head=p;
    if(r->profiling){r->profile.target_allocs++;r->profile.target_alloc_ns+=profile_elapsed(started);}
    return p->id;
}
uint32_t rg64_color_create(rg64 *r,int w,int h){return add_image(r,w,h,0);}
int rg64_color_upload(rg64 *r,uint32_t id,const void *rgba,size_t size){
    Image *p=r?find_image(r->colors,id):NULL;
    if(!p||!rgba||(size_t)p->width>SIZE_MAX/4/(size_t)p->height||
       size<(size_t)p->width*p->height*4||!rg64_flush(r))return 0;
    uint64_t started=profile_start(r);
    bind_texture(r,0,id);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,p->width,p->height,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    int ok=renderer_error(r)==GL_NO_ERROR;
    if(ok&&p->coverage)ok=clear_receiver_dz(r,p->coverage,1);
    if(!ok)r->failed=1;
    if(ok&&r->profiling){
        r->profile.color_upload_bytes+=(uint64_t)p->width*(uint64_t)p->height*4u;
        r->profile.color_upload_ns+=profile_elapsed(started);
    }
    return ok;
}
uint32_t rg64_depth_create(rg64 *r,int w,int h){return add_image(r,w,h,1);}
int rg64_depth_upload(rg64 *r,uint32_t id,const uint32_t *samples,size_t count){
    Image *p=r?find_image(r->depths,id):NULL;
    if(!p||!r->sampled_depth||!samples||
       (size_t)p->width>SIZE_MAX/sizeof(*samples)/(size_t)p->height||
       count!=(size_t)p->width*p->height||!rg64_flush(r))return 0;
    bind_texture(r,0,id);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,p->width,p->height,
                    GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,samples);
    if(id==r->decal_source||id==r->decal_scratch)r->decal_source=0;
    if(!gl_ok(r,"sampled depth upload")||!clear_receiver_dz(r,p->receiver_dz,1))return 0;
    r->stats.upload_bytes+=(uint64_t)count*sizeof(*samples);
    return 1;
}
static void attach_target(rg64 *r,uint32_t color,uint32_t depth){
    glBindFramebuffer(GL_FRAMEBUFFER,r->target_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    if(r->sampled_depth)glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
    else glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
    if(!color)glBindFramebuffer(GL_FRAMEBUFFER,0);
}
int rg64_bind_target(rg64 *r,uint32_t color,uint32_t depth){
    if(!r||(!color&&depth))return 0;
    Image *c=color?find_image(r->colors,color):NULL;
    Image *d=depth?find_image(r->depths,depth):NULL;
    if((color&&!c)||(depth&&(!d||d->width!=c->width||d->height!=c->height)))return 0;
    if(!rg64_flush(r))return 0;
    uint64_t started=profile_start(r);
    if(color!=r->active_color||depth!=r->active_depth){
        attach_target(r,color,depth);
        GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        int valid=gl_ok(r,"bind target");
        if(status!=GL_FRAMEBUFFER_COMPLETE||!valid){
            fprintf(stderr,"RGDS64 bind target: framebuffer status=0x%04x color=%u depth=%u\n",
                (unsigned)status,color,depth);
            attach_target(r,r->active_color,r->active_depth);return 0;
        }
        r->active_color=color;r->active_depth=depth;
        r->width=c?c->width:r->surface_width;r->height=c?c->height:r->surface_height;
        r->stats.target_switches++;
    }
    glViewport(0,0,r->width,r->height);glDisable(GL_SCISSOR_TEST);glDisable(GL_DITHER);
    r->scissor_enabled=0;int ok=renderer_error(r)==GL_NO_ERROR;
    if(r->profiling)r->profile.target_bind_ns+=profile_elapsed(started);
    return ok;
}
static int delete_image(rg64 *r,uint32_t id,int depth){
    if(!r||!id||id==(depth?r->active_depth:r->active_color)||!rg64_flush(r))return 0;
    Image **p=depth?&r->depths:&r->colors;
    while(*p&&(*p)->id!=id)p=&(*p)->next;
    if(!*p)return 0;
    Image *gone=*p;*p=gone->next;
    if(depth){
        if(id==r->decal_source)r->decal_source=0;
        if(id==r->decal_scratch){r->decal_scratch=0;r->decal_source=0;}
    }else if(id==r->blend_scratch)r->blend_scratch=0;
    if(depth&&!r->sampled_depth)glDeleteRenderbuffers(1,&gone->id);
    else delete_texture(r,gone->id);
    if(gone->receiver_dz)delete_texture(r,gone->receiver_dz);
    if(gone->coverage)delete_texture(r,gone->coverage);
    free(gone);return renderer_error(r)==GL_NO_ERROR;
}
int rg64_color_delete(rg64 *r,uint32_t id){return delete_image(r,id,0);}
int rg64_depth_delete(rg64 *r,uint32_t id){return delete_image(r,id,1);}
static int copy_color_rect(rg64 *r,uint32_t dst,uint32_t src,const CopyRect *region){
    if(!r||!dst||!src||dst==src)return 0;
    Image *d=find_image(r->colors,dst),*s=find_image(r->colors,src);
    if(!d||!s||(region&&(s->width!=d->width||s->height!=d->height||
       region->x0<0||region->y0<0||region->x1>s->width||region->y1>s->height||
       region->x0>=region->x1||region->y0>=region->y1))||!rg64_flush(r))return 0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,r->copy_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,src,0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,r->copy_draw_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,dst,0);
    int ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&
           glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    glDisable(GL_SCISSOR_TEST);
    if(ok){
        int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_COLOR_COPY);
        if(region)glBlitFramebuffer(region->x0,region->y0,region->x1,region->y1,
            region->x0,region->y0,region->x1,region->y1,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        else glBlitFramebuffer(0,0,s->width,s->height,0,0,d->width,d->height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    }
    /* Detach immediately so a deleted image never remains alive via a copy FBO. */
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    int valid=gl_ok(r,"color copy");
    ok=ok&&valid;
    if(ok)r->stats.color_copies++;
    return ok;
}

/* R8 auxiliary copy, independent of color and depth. No CPU readback.
 * Both FBOs are temporary and detached before restoring draw/read state. */
static int copy_aux_rect(rg64 *r,GLuint dst,GLuint src,CopyRect d,CopyRect s){
    if(!dst||!src||dst==src)return 0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,r->copy_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,src,0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,r->copy_draw_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,dst,0);
    int ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&
           glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    glDisable(GL_SCISSOR_TEST);
    if(ok){
        int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_AUX_COPY);
        glBlitFramebuffer(s.x0,s.y0,s.x1,s.y1,d.x0,d.y0,d.x1,d.y1,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    }
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    int valid=gl_ok(r,"coverage copy");return ok&&valid;
}
static int ensure_coverage(rg64 *r,Image *im){
    if(im->coverage)return 1;
    GLuint id=alloc_receiver_dz(r,im->width,im->height);
    if(!id)return 0;
    if(!clear_receiver_dz(r,id,1)){delete_texture(r,id);return 0;}
    im->coverage=id;return 1;
}
int rg64_copy_color(rg64 *r,uint32_t dst,uint32_t src){
    if(!copy_color_rect(r,dst,src,NULL))return 0;
    if(!r->coverage_enabled)return 1;
    Image *d=find_image(r->colors,dst),*s=find_image(r->colors,src);
    if(!s->coverage){
        if(d->coverage&&!clear_receiver_dz(r,d->coverage,1)){r->failed=1;return 0;}
        return 1;
    }
    if(!ensure_coverage(r,d)||!copy_aux_rect(r,d->coverage,s->coverage,
       (CopyRect){0,0,d->width,d->height},(CopyRect){0,0,s->width,s->height})){
        r->failed=1;return 0;
    }
    return 1;
}

static int copy_depth_rect(rg64 *r,uint32_t dst,uint32_t src,const CopyRect *region){
    if(!r||!r->sampled_depth||!dst||!src||dst==src)return 0;
    Image *d=find_image(r->depths,dst),*s=find_image(r->depths,src);
    if(!d||!s||d->width!=s->width||d->height!=s->height||
       (region&&(region->x0<0||region->y0<0||region->x1>s->width||region->y1>s->height||
       region->x0>=region->x1||region->y0>=region->y1))||!rg64_flush(r))return 0;
    CopyRect b=region?*region:(CopyRect){0,0,s->width,s->height};
    const GLenum none=GL_NONE,color=GL_COLOR_ATTACHMENT0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,r->copy_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,src,0);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,r->copy_draw_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,dst,0);
    glDrawBuffers(1,&none);
    int ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&
           glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    glDisable(GL_SCISSOR_TEST);
    if(ok){
        uint64_t started=r->shader_metrics?profile_clock():0;
        int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_DEPTH_COPY);
        glBlitFramebuffer(b.x0,b.y0,b.x1,b.y1,b.x0,b.y0,b.x1,b.y1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        if(timed)rg64_gpu_timer_end(&r->gpu_timer);
        if(r->shader_metrics){r->depth_blits++;r->depth_blit_ns+=profile_elapsed(started);}
    }
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,0,0);
    glReadBuffer(color);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,0,0);
    glDrawBuffers(1,&color);
    /* Copy independent receiver metadata with Z, including the immutable
     * decal snapshot. No CPU synchronization or readback is introduced. */
    if(ok&&r->receiver_dz){
        if(!d->receiver_dz||!s->receiver_dz)ok=0;
        else{
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,s->receiver_dz,0);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,d->receiver_dz,0);
            ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&
               glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
            if(ok){
                uint64_t started=r->shader_metrics?profile_clock():0;
                int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_AUX_COPY);
                glBlitFramebuffer(b.x0,b.y0,b.x1,b.y1,b.x0,b.y0,b.x1,b.y1,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                if(timed)rg64_gpu_timer_end(&r->gpu_timer);
                if(r->shader_metrics){r->receiver_dz_blits++;r->receiver_dz_blit_ns+=profile_elapsed(started);}
            }
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    if(dst==r->decal_source||dst==r->decal_scratch)r->decal_source=0;
    int valid=gl_ok(r,"depth copy");
    return ok&&valid;
}
int rg64_copy_depth(rg64 *r,uint32_t dst,uint32_t src){return copy_depth_rect(r,dst,src,NULL);}
static int init_present(rg64 *r){
    if(r->present_program)return 1;
    const char *vs="#version 300 es\nprecision highp float;out vec2 uv;"
        "void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));"
        "uv=p;gl_Position=vec4(p*2.0-1.0,0.0,1.0);}\n";
    const char *fs="#version 300 es\nprecision highp float;in vec2 uv;"
        "uniform sampler2D image;out vec4 frag;"
        "void main(){frag=texture(image,uv);}\n";
    char error[1024]={0};
    GLuint v=shader(r,GL_VERTEX_SHADER,vs,error,sizeof error);
    GLuint f=v?shader(r,GL_FRAGMENT_SHADER,fs,error,sizeof error):0;
    GLuint program=0;
    if(v&&f)program=link_program(r,v,f,error,sizeof error);
    if(v)glDeleteShader(v);
    if(f)glDeleteShader(f);
    if(!program){fprintf(stderr,"RGDS64 present shader: %s\n",error);return 0;}
    use_program(r,program);
    GLint image=glGetUniformLocation(program,"image");
    uniform1(r,image,0);
    glGenVertexArrays(1,&r->present_vao);
    glGenSamplers(2,r->present_sampler);
    for(int i=0;i<2;i++){
        glSamplerParameteri(r->present_sampler[i],GL_TEXTURE_MIN_FILTER,i?GL_LINEAR:GL_NEAREST);
        glSamplerParameteri(r->present_sampler[i],GL_TEXTURE_MAG_FILTER,i?GL_LINEAR:GL_NEAREST);
        glSamplerParameteri(r->present_sampler[i],GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glSamplerParameteri(r->present_sampler[i],GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    }
    int valid=gl_ok(r,"initialize present shader");
    if(!valid||image<0||!r->present_vao||!r->present_sampler[0]||!r->present_sampler[1]){
        use_program(r,0);glDeleteProgram(program);
        glDeleteVertexArrays(1,&r->present_vao);r->present_vao=0;
        glDeleteSamplers(2,r->present_sampler);r->present_sampler[0]=r->present_sampler[1]=0;
        return 0;
    }
    r->present_program=program;return 1;
}
/* Background and Z probe use byte-identical full-screen vertex stages.
 * Retain their compiled stage in this context; presentation needs UV and
 * keeps its separate existing vertex source. */
static GLuint helper_vertex(rg64 *r,char *error,size_t n){
    if(!r->helper_vertex_shader){
        const char *vs="#version 300 es\n"
            "void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));"
            "gl_Position=vec4(p*2.0-1.0,0.0,1.0);}\n";
        r->helper_vertex_shader=shader(r,GL_VERTEX_SHADER,vs,error,n);
    }
    return r->helper_vertex_shader;
}
static int init_background(rg64 *r){
    if(r->bg_program)return 1;
    if(!init_present(r))return 0;
    char fs[2048];
    snprintf(fs,sizeof fs,"#version 300 es\nprecision highp float;precision highp int;"
        "uniform highp sampler2D image;uniform ivec4 frame;uniform uvec4 src;"
        "uniform ivec4 flags;uniform int target_height;%s"
        "void main(){ivec2 p=ivec2(int(gl_FragCoord.x),target_height-1-int(gl_FragCoord.y))-frame.xy;"
        "if(any(lessThan(p,ivec2(0)))||any(greaterThanEqual(p,frame.zw)))discard;"
        "ivec2 wh=textureSize(image,0);"
        "ivec2 q=ivec2(((src.xy+uvec2(p)*src.zw)>>10u)%%uvec2(wh));"
        "if(flags.x!=0)q.x=wh.x-1-q.x;if(flags.y!=0)q.y=wh.y-1-q.y;"
        "vec4 c=texelFetch(image,q,0);if(flags.z!=0&&c.a<0.5)discard;"
        "frag=vec4(c.rgb,flags.w!=0?1.0:c.a);%s}\n",
        r->coverage_enabled?"layout(location=0) out vec4 frag;layout(location=2) out vec4 coverage_out;":"out vec4 frag;",
        r->coverage_enabled?"coverage_out=vec4(0.0,0.0,0.0,1.0);":"");
    char error[1024]={0};
    GLuint v=helper_vertex(r,error,sizeof error);
    GLuint f=v?shader(r,GL_FRAGMENT_SHADER,fs,error,sizeof error):0,program=0;
    if(v&&f)program=link_program(r,v,f,error,sizeof error);
    if(f)glDeleteShader(f);
    if(!program){fprintf(stderr,"RGDS64 background shader: %s\n",error);return 0;}
    use_program(r,program);
    GLint image=glGetUniformLocation(program,"image");
    uniform1(r,image,0);
    GLint frame=glGetUniformLocation(program,"frame"),src=glGetUniformLocation(program,"src"),
        flags=glGetUniformLocation(program,"flags"),height=glGetUniformLocation(program,"target_height");
    int valid=gl_ok(r,"initialize background");
    if(!valid||image<0||frame<0||src<0||flags<0||height<0){
        use_program(r,0);glDeleteProgram(program);return 0;
    }
    r->bg_program=program;r->bg_frame=frame;r->bg_source=src;
    r->bg_flags=flags;r->bg_height=height;return 1;
}
/* Auxiliary outputs use distinct attachment slots even when there is
 * only coverage and no depth metadata. GLES3 guarantees four draw buffers. */
static void detach_aux(GLuint dz,GLuint cv){
    const GLenum color=GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1,&color);
    if(dz)glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,0,0);
    if(cv)glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT2,GL_TEXTURE_2D,0,0);
}
static int attach_aux(rg64 *r,GLuint dz,GLuint cv){
    if(!dz&&!cv)return 1;
    const GLenum buffers[3]={GL_COLOR_ATTACHMENT0,dz?GL_COLOR_ATTACHMENT1:GL_NONE,cv?GL_COLOR_ATTACHMENT2:GL_NONE};
    if(dz)glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,dz,0);
    if(cv)glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT2,GL_TEXTURE_2D,cv,0);
    glDrawBuffers(cv?3:2,buffers);
    int ok=glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    int valid=gl_ok(r,"attach auxiliary outputs");
    if(!ok||!valid){detach_aux(dz,cv);return 0;}return 1;
}
static GLuint active_coverage(rg64 *r){
    if(!r->coverage_enabled)return 0;
    Image *c=r->active_color?find_image(r->colors,r->active_color):NULL;
    return c?c->coverage:0;
}
int rg64_draw_background(rg64 *r,uint32_t source,const rg64_background *b){
    if(!r||!b||!source||source==r->active_color||
       (!find_image(r->textures,source)&&!find_image(r->colors,source))||
       b->width<=0||b->height<=0||b->width>16384||b->height>16384||
       b->x<-16384||b->x>16384||b->y<-16384||b->y>16384||
       !b->step_s||!b->step_t||!rg64_flush(r)||!init_background(r))return 0;
    /* Shader uses unsigned arithmetic matching S2DEX's fixed-point step.
       Limit it before submission to avoid wrapped source calculations. */
    if((uint64_t)b->origin_s+(uint64_t)(b->width-1)*b->step_s>UINT32_MAX||
       (uint64_t)b->origin_t+(uint64_t)(b->height-1)*b->step_t>UINT32_MAX)return 0;
    const rg64_state state={0};apply_draw_state(r,&state);
    use_program(r,r->bg_program);sample_texture(r,0,source);
    glUniform4i(r->bg_frame,b->x,b->y,b->width,b->height);
    glUniform4ui(r->bg_source,b->origin_s,b->origin_t,b->step_s,b->step_t);
    glUniform4i(r->bg_flags,!!b->flip_x,!!b->bottom_up,!!b->alpha_test,!!b->force_opaque);
    uniform1(r,r->bg_height,r->height);
    GLuint cv=active_coverage(r);
    if(!attach_aux(r,0,cv))return 0;
    int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_DRAW);
    glBindVertexArray(r->present_vao);glDrawArrays(GL_TRIANGLES,0,3);glBindVertexArray(r->vao);
    if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    if(cv)detach_aux(0,cv);
    if(!gl_ok(r,"draw background")){r->failed=1;return 0;}
    r->stats.draw_calls++;r->stats.triangles++;return 1;
}
int rg64_enable_sampled_depth(rg64 *r){
    if(!r||r->depths||r->failed||!rg64_flush(r))return 0;
    r->sampled_depth=1;return 1;
}
static int init_depth_probe(rg64 *r){
    if(r->depth_probe_program)return 1;
    if(!init_present(r))return 0;
    const char *fs="#version 300 es\nprecision highp float;precision highp int;"
        "uniform highp sampler2D depth_image;uniform ivec2 coord[32];out vec4 frag;"
        "void main(){uint z=uint(clamp(texelFetch(depth_image,coord[int(gl_FragCoord.x)],0).r,0.0,1.0)*262143.0+0.5);"
        "frag=vec4(float(z&255u),float((z>>8)&255u),float((z>>16)&255u),255.0)/255.0;}\n";
    char error[1024]={0};
    GLuint v=helper_vertex(r,error,sizeof error);
    GLuint f=v?shader(r,GL_FRAGMENT_SHADER,fs,error,sizeof error):0,program=0;
    if(v&&f)program=link_program(r,v,f,error,sizeof error);
    if(f)glDeleteShader(f);
    if(!program){fprintf(stderr,"depth probe shader: %s\n",error);return 0;}
    GLuint color=alloc_texture(r,RG64_DEPTH_BATCH_MAX,1,NULL),fbo=0;
    if(color){
        glGenFramebuffers(1,&fbo);glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    }
    int complete=color&&fbo&&glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    int valid=gl_ok(r,"depth probe FBO");
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    use_program(r,program);
    GLint image=glGetUniformLocation(program,"depth_image"),coord=glGetUniformLocation(program,"coord[0]");
    uniform1(r,image,0);
    int uniforms_ok=gl_ok(r,"depth probe initialization");
    if(!complete||!valid||!uniforms_ok||image<0||coord<0){
        use_program(r,0);glDeleteProgram(program);
        if(fbo)glDeleteFramebuffers(1,&fbo);
        if(color)delete_texture(r,color);
        return 0;
    }
    r->depth_probe_program=program;r->depth_probe_fbo=fbo;r->depth_probe_color=color;
    r->depth_probe_coord=coord;return 1;
}
int rg64_read_depth18_many(rg64 *r,uint32_t depth,const int xy[][2],unsigned count,uint32_t *values){
    Image *d=r?find_image(r->depths,depth):NULL;
    if(!r||!r->sampled_depth||!d||!xy||!values||!count||count>RG64_DEPTH_BATCH_MAX)return 0;
    GLint coords[RG64_DEPTH_BATCH_MAX][2];
    for(unsigned i=0;i<count;i++){
        if(xy[i][0]<0||xy[i][1]<0||xy[i][0]>=d->width||xy[i][1]>=d->height)return 0;
        coords[i][0]=xy[i][0];coords[i][1]=d->height-1-xy[i][1];
    }
    if(!rg64_flush(r)||!init_depth_probe(r))return 0;
    glBindFramebuffer(GL_FRAMEBUFFER,r->depth_probe_fbo);
    glDisable(GL_SCISSOR_TEST);glViewport(0,0,(GLsizei)count,1);
    const rg64_state state={0};apply_draw_state(r,&state);
    use_program(r,r->depth_probe_program);sample_texture(r,0,depth);
    glUniform2iv(r->depth_probe_coord,(GLsizei)count,&coords[0][0]);
    int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_PROBE);
    glBindVertexArray(r->present_vao);glDrawArrays(GL_TRIANGLES,0,3);glBindVertexArray(r->vao);
    if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    uint8_t rgba[RG64_DEPTH_BATCH_MAX][4];
    uint64_t started=r->shader_metrics?profile_clock():0;
    glReadPixels(0,0,(GLsizei)count,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    if(r->shader_metrics){r->depth_readbacks++;r->depth_samples+=count;r->depth_readback_ns+=profile_elapsed(started);}
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    glViewport(0,0,r->width,r->height);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    if(!gl_ok(r,"sample depth batch"))return 0;
    r->stats.readbacks++;
    for(unsigned i=0;i<count;i++){
        values[i]=(uint32_t)rgba[i][0]|((uint32_t)rgba[i][1]<<8)|((uint32_t)rgba[i][2]<<16);
        if(values[i]>262143u)return 0;
    }
    return 1;
}
int rg64_read_depth18(rg64 *r,uint32_t depth,int x,int y,uint32_t *value){
    const int xy[1][2]={{x,y}};
    return rg64_read_depth18_many(r,depth,xy,1,value);
}
static int init_depth_export(rg64 *r,int w,int h){
    if(!r->depth_export_program){
        if(!init_present(r))return 0;
        const char *fs="#version 300 es\nprecision highp float;precision highp int;"
            "uniform highp sampler2D depth_image;uniform ivec2 origin;out vec4 frag;"
            "void main(){uint z=uint(clamp(texelFetch(depth_image,origin+ivec2(gl_FragCoord.xy),0).r,0.0,1.0)*262143.0+0.5);"
            "frag=vec4(float(z&255u),float((z>>8)&255u),float((z>>16)&255u),255.0)/255.0;}\n";
        char error[1024]={0};
        GLuint v=helper_vertex(r,error,sizeof error);
        GLuint f=v?shader(r,GL_FRAGMENT_SHADER,fs,error,sizeof error):0,program=0;
        if(v&&f)program=link_program(r,v,f,error,sizeof error);
        if(f)glDeleteShader(f);
        if(!program){fprintf(stderr,"depth export shader: %s\n",error);return 0;}
        use_program(r,program);
        GLint sampler=glGetUniformLocation(program,"depth_image"),origin=glGetUniformLocation(program,"origin");
        uniform1(r,sampler,0);
        if(!gl_ok(r,"depth export initialization")||sampler<0||origin<0){
            use_program(r,0);glDeleteProgram(program);return 0;
        }
        r->depth_export_program=program;r->depth_export_origin=origin;
    }
    if(!r->depth_export_color||r->depth_export_w<w||r->depth_export_h<h){
        /* Retain storage for repeated loads, but never use old contents. */
        int nw=r->depth_export_w>w?r->depth_export_w:w,nh=r->depth_export_h>h?r->depth_export_h:h;
        GLuint replacement=alloc_texture(r,nw,nh,NULL);
        if(!replacement)return 0;
        if(r->depth_export_color)delete_texture(r,r->depth_export_color);
        r->depth_export_color=replacement;r->depth_export_w=nw;r->depth_export_h=nh;
    }
    return 1;
}
int rg64_read_depth18_region(rg64 *r,uint32_t depth,int x,int y,int w,int h,uint32_t *values,size_t count){
    Image *d=r?find_image(r->depths,depth):NULL;
    if(!r||!r->sampled_depth||!d||!values||x<0||y<0||w<=0||h<=0||
       x>d->width||w>d->width-x||y>d->height||h>d->height-y||
       (size_t)w>SIZE_MAX/(size_t)h||(size_t)w*h>SIZE_MAX/sizeof *values||
       count<(size_t)w*h)return 0;
    if(!rg64_flush(r)||!init_depth_export(r,w,h))return 0;
    const GLenum attachment=GL_COLOR_ATTACHMENT0;
    glBindFramebuffer(GL_FRAMEBUFFER,r->copy_draw_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,attachment,GL_TEXTURE_2D,r->depth_export_color,0);
    glDrawBuffers(1,&attachment);glReadBuffer(attachment);
    int ok=glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    glDisable(GL_SCISSOR_TEST);glViewport(0,0,w,h);
    if(ok){
        const rg64_state state={0};apply_draw_state(r,&state);
        use_program(r,r->depth_export_program);sample_texture(r,0,depth);
        glUniform2i(r->depth_export_origin,x,d->height-y-h);
        int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_PROBE);
    glBindVertexArray(r->present_vao);glDrawArrays(GL_TRIANGLES,0,3);glBindVertexArray(r->vao);
    if(timed)rg64_gpu_timer_end(&r->gpu_timer);
        uint64_t started=r->shader_metrics?profile_clock():0;
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,values);
        if(r->shader_metrics){r->depth_readbacks++;r->depth_samples+=(uint64_t)w*h;r->depth_readback_ns+=profile_elapsed(started);}
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER,attachment,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    glViewport(0,0,r->width,r->height);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    if(!gl_ok(r,"sample depth region")||!ok)return 0;
    r->stats.readbacks++;
    /* The caller owns aligned uint32_t storage; reading its object
     * representation through unsigned char is portable on both endians. */
    const unsigned char *raw=(const unsigned char *)values;
    for(size_t i=0;i<(size_t)w*h;i++){
        uint32_t v=(uint32_t)raw[4*i]|((uint32_t)raw[4*i+1]<<8)|((uint32_t)raw[4*i+2]<<16);
        if(v>262143u)return 0;
        values[i]=v;
    }
    return 1;
}
int rg64_set_present_mode(rg64 *r,int mode){
    if(!r||(mode!=RG64_PRESENT_BLIT&&mode!=RG64_PRESENT_TEXTURE)||!rg64_flush(r))return 0;
    if(mode==RG64_PRESENT_TEXTURE&&!init_present(r))return 0;
    r->present_mode=mode;return 1;
}
static int present_texture(rg64 *r,uint32_t src,int x,int y,int w,int h,int linear,int clear_outside){
    if(!init_present(r))return 0;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if(status!=GL_FRAMEBUFFER_COMPLETE){
        fprintf(stderr,"RGDS64 present texture: default framebuffer status=0x%04x\n",(unsigned)status);
        glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);return 0;
    }
    glDisable(GL_SCISSOR_TEST);
    if(clear_outside&&(x||y||w!=r->surface_width||h!=r->surface_height)){
        glClearColor(0.f,0.f,0.f,1.f);glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport(x,r->surface_height-y-h,w,h);
    const rg64_state state={0};apply_draw_state(r,&state);
    use_program(r,r->present_program);
    sample_texture(r,0,src);
    glBindSampler(0,r->present_sampler[linear]);
    /* Dedicated shader uses gl_VertexID and an empty VAO.
       No vertex upload or mutation of game texture sampling parameters. */
    glBindVertexArray(r->present_vao);
    int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_PRESENT);
    glDrawArrays(GL_TRIANGLES,0,3);
    if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    glBindVertexArray(r->vao);
    glBindSampler(0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    glViewport(0,0,r->width,r->height);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    if(!gl_ok(r,"present texture"))return 0;
    r->stats.present_draws++;return 1;
}
int rg64_present_color(rg64 *r,uint32_t src,int x,int y,int w,int h,int linear){
    if(!r||x<0||y<0||w<=0||h<=0||(linear!=0&&linear!=1)||
       x>r->surface_width||w>r->surface_width-x||
       y>r->surface_height||h>r->surface_height-y||
       eglGetCurrentContext()!=r->context||eglGetCurrentSurface(EGL_DRAW)!=r->surface){
        fprintf(stderr,"RGDS64 present: invalid region or current EGL drawable\n");return 0;
    }
    Image *s=find_image(r->colors,src);
    if(!s||!rg64_flush(r)){
        fprintf(stderr,"RGDS64 present: missing source or flush failed\n");return 0;
    }
    if(r->present_mode==RG64_PRESENT_TEXTURE)return present_texture(r,src,x,y,w,h,linear,1);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,r->copy_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,src,0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    GLenum read_status=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER);
    GLenum draw_status=glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    int ok=read_status==GL_FRAMEBUFFER_COMPLETE&&draw_status==GL_FRAMEBUFFER_COMPLETE;
    if(!ok)fprintf(stderr,"RGDS64 present blit: framebuffer read=0x%04x draw=0x%04x\n",
        (unsigned)read_status,(unsigned)draw_status);
    glDisable(GL_SCISSOR_TEST);
    if(ok){
        if(x||y||w!=r->surface_width||h!=r->surface_height){
            glClearColor(0.f,0.f,0.f,1.f);glClear(GL_COLOR_BUFFER_BIT);
        }
        int bottom=r->surface_height-y-h;
        int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_PRESENT);
        glBlitFramebuffer(0,0,s->width,s->height,x,bottom,x+w,bottom+h,
                          GL_COLOR_BUFFER_BIT,linear?GL_LINEAR:GL_NEAREST);
        if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    }
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(r->scissor_enabled)glEnable(GL_SCISSOR_TEST);
    ok=gl_ok(r,"present blit")&&ok;
    if(ok)r->stats.present_blits++;
    return ok;
}

static int valid_tile(const rg64_tile *t){
    return t->mode==0||(t->mode<=2&&t->cms<=3&&t->cmt<=3&&t->masks<=15&&
        t->maskt<=15&&t->shifts<=15&&t->shiftt<=15&&t->uls<=4095&&t->ult<=4095&&
        t->clip_width&&t->clip_height);
}
static float shift_scale(unsigned sh){
    return sh<=10?1.0f/(float)(1u<<sh):(float)(1u<<(16-sh));
}
static void tile_uniforms(rg64 *r,const MaterialProgram *p,const rg64_material *m){
    for(unsigned i=0;i<2;++i){
        const rg64_tile *t=&m->tile[i];
        if(!(p->textures&(1u<<i))||!t->mode)continue;
        if(p->uniforms_valid&&tile_equal(t,&p->last.tile[i]))continue;
        if(p->transform[i]>=0){
            glUniform4f(p->transform[i],shift_scale(t->shifts),shift_scale(t->shiftt),
                       (float)t->uls*8.f,(float)t->ult*8.f);r->stats.uniform_updates++;
        }
        if(p->cm[i]>=0){glUniform4i(p->cm[i],t->cms,t->cmt,t->masks,t->maskt);r->stats.uniform_updates++;}
        if(p->clipwh[i]>=0){glUniform2i(p->clipwh[i],t->clip_width,t->clip_height);r->stats.uniform_updates++;}
    }
}

static CopyRect full_rect(int w,int h){return (CopyRect){0,0,w,h};}
static int contains_rect(CopyRect a,CopyRect b){
    return a.x0<=b.x0&&a.y0<=b.y0&&a.x1>=b.x1&&a.y1>=b.y1;
}
static CopyRect union_rect(CopyRect a,CopyRect b){
    return (CopyRect){a.x0<b.x0?a.x0:b.x0,a.y0<b.y0?a.y0:b.y0,
        a.x1>b.x1?a.x1:b.x1,a.y1>b.y1?a.y1:b.y1};
}
static uint64_t rect_pixels(CopyRect r){return (uint64_t)(r.x1-r.x0)*(uint64_t)(r.y1-r.y0);}
/* Conservative projected bounds. Positive finite W guarantees that
 * perspective-divided extrema bound the clipped polygon. If this cannot
 * be established, or the bounds are empty, use the full image.
 * One guard pixel protects subpixel raster rounding. The scissor is
 * already expressed in integer target pixels, with the Y axis inverted. */
static CopyRect draw_bounds(const rg64 *r,const rg64_vertex *v,size_t count){
    CopyRect full=full_rect(r->width,r->height);
    double minx=INFINITY,miny=INFINITY,maxx=-INFINITY,maxy=-INFINITY;
    for(size_t i=0;i<count;i++){
        double w=v[i].position[3];
        if(!isfinite(w)||w<=0)return full;
        double x=((double)v[i].position[0]/w+1)*r->width*.5;
        double y=((double)v[i].position[1]/w+1)*r->height*.5;
        if(!isfinite(x)||!isfinite(y))return full;
        minx=fmin(minx,x);miny=fmin(miny,y);maxx=fmax(maxx,x);maxy=fmax(maxy,y);
    }
    CopyRect b={(int)fmax(0,fmin(r->width,floor(minx)-1)),
        (int)fmax(0,fmin(r->height,floor(miny)-1)),
        (int)fmax(0,fmin(r->width,ceil(maxx)+1)),
        (int)fmax(0,fmin(r->height,ceil(maxy)+1))};
    if(r->scissor_enabled){
        CopyRect sc={r->scissor_box[0],r->height-r->scissor_box[1]-r->scissor_box[3],
                     r->scissor_box[0]+r->scissor_box[2],r->height-r->scissor_box[1]};
        if(b.x0<sc.x0)b.x0=sc.x0;if(b.y0<sc.y0)b.y0=sc.y0;
        if(b.x1>sc.x1)b.x1=sc.x1;if(b.y1>sc.y1)b.y1=sc.y1;
    }
    return b.x0<b.x1&&b.y0<b.y1?b:full;
}
static int valid_draw(const rg64 *r,const rg64_state *s,const rg64_material *m,const rg64_vertex *v,size_t count){
    if(!r||r->failed||!s||!v||!count||count%3||count>INT_MAX||count>PTRDIFF_MAX/sizeof *v)return 0;
    if(r->active_color){
        if(s->texture==r->active_color||(m&&m->texture1==r->active_color))return 0;
        if(!r->active_depth&&(s->depth_test||s->depth_write))return 0;
    }
    return !m||((m->cycles==1||m->cycles==2)&&valid_tile(&m->tile[0])&&valid_tile(&m->tile[1]));
}
/* A cheap sample chooses a candidate, not identity: the complete vertex
 * bytes are compared before reuse. Offsets are valid only in the current
 * append-only VBO store; orphaning drops the entire index. */
static uint64_t vertex_fingerprint(const void *data,size_t bytes){
    const unsigned char *p=data;uint64_t x=bytes;
    for(unsigned i=0;i<4;i++){
        uint32_t w;size_t off=(bytes-sizeof w)*i/3;
        memcpy(&w,p+off,sizeof w);x=(x^w)*UINT64_C(0x9e3779b185ebca87);x^=x>>29;
    }
    return x;
}
static int draw_one(rg64 *r,const rg64_state *s,const rg64_material *m,const rg64_vertex *v,size_t count,int resident_decal,int memory_blend,const Rg64RdpPrimitive *rdp){
    if(!valid_draw(r,s,m,v,count))return 0;
    /* Only resolve ownership at an actual draw boundary, not each
     * submitted triangle. Color and texture IDs share a GL namespace;
     * sampled depth and hidden metadata are not public color sources. */
    if((s->texture&&!find_image(r->textures,s->texture)&&!find_image(r->colors,s->texture))||
       (m&&m->texture1&&!find_image(r->textures,m->texture1)&&!find_image(r->colors,m->texture1)))return 0;
    size_t bytes=count*sizeof *v;
    int direct=r->decal_direct&&resident_decal;
    /* The direct path is strictly read-only, with a real sampled depth
     * texture and a color FBO. Never sample an attached depth image. */
    if(direct&&(!r->sampled_depth||!r->active_depth||!r->active_color||
                s->depth_test||s->depth_write))return 0;
    uint32_t source=direct?r->active_depth:r->decal_scratch;
    Image *receiver=r->receiver_dz&&s->depth_write&&r->active_depth?
        find_image(r->depths,r->active_depth):NULL;
    GLuint dz=receiver?receiver->receiver_dz:0,cv=active_coverage(r);
    int variant=dz?RG64_DEPTH_RECEIVER_WRITE:resident_decal;
    MaterialProgram *p=m?material_program(r,m,variant,
        s->blend&&!memory_blend?0:r->color_quantization,memory_blend,rdp?2:r->coverage_enabled?1:0):NULL;
    if(m&&!p)return 0;
    uint64_t started=profile_start(r);
    if(m){
        use_program(r,p->program);
        int affine=!!s->affine_shade;
        if(!p->uniforms_valid||p->last_affine!=affine)uniform1(r,p->affine_shade,affine);
        if(!p->uniforms_valid||memcmp(p->last.primitive,m->primitive,4))
            uniform_color(r,p->prim,m->primitive);
        if(!p->uniforms_valid||memcmp(p->last.environment,m->environment,4))
            uniform_color(r,p->envc,m->environment);
        if(!p->uniforms_valid||p->last.lod_fraction!=m->lod_fraction)uniform1(r,p->lod,m->lod_fraction);
        if(!p->uniforms_valid||p->last.primitive_lod_fraction!=m->primitive_lod_fraction)
            uniform1(r,p->plod,m->primitive_lod_fraction);
        if(!p->uniforms_valid||p->last.alpha_threshold!=m->alpha_threshold)uniform1(r,p->alpha_ref,m->alpha_threshold);
        if(!p->uniforms_valid||p->last.alpha_compare!=m->alpha_compare)uniform1(r,p->alpha_mode,m->alpha_compare);
        if(!p->uniforms_valid||p->last.coverage_times_alpha!=m->coverage_times_alpha)
            uniform1(r,p->coverage_alpha,m->coverage_times_alpha);
        if(!p->uniforms_valid||p->last_target_height!=r->height){
            uniform1(r,p->target_height,r->height);p->last_target_height=r->height;
        }
        if(!p->uniforms_valid||p->last.fog_blend!=m->fog_blend)uniform1(r,p->fog_blend,m->fog_blend);
        if(!p->uniforms_valid||memcmp(p->last.fog_color,m->fog_color,4))uniform_color(r,p->fog_color,m->fog_color);
        if(!p->uniforms_valid||p->last.opaque_after_alpha_test!=m->opaque_after_alpha_test)
            uniform1(r,p->opaque_after_alpha_test,m->opaque_after_alpha_test);
        tile_uniforms(r,p,m);
        p->last=*m;p->last_affine=affine;p->uniforms_valid=1;
        if(p->textures&1)sample_texture(r,0,s->texture?s->texture:r->black);
        if(p->textures&2)sample_texture(r,1,m->texture1?m->texture1:r->black);
        if(memory_blend||rdp)sample_texture(r,4,r->blend_scratch);
        if(rdp){
            Image *z=rdp->depth_compare?find_image(r->depths,r->decal_scratch):NULL;
            if(rdp->depth_compare&&(!z||!z->receiver_dz))return 0;
            sample_texture(r,2,z?z->id:r->black);sample_texture(r,3,z?z->receiver_dz:r->black);
            sample_texture(r,5,r->coverage_snapshot);sample_texture(r,6,r->divider_lut);
            glUniform4fv(p->rdp_pos,3,rdp->position);glUniform2fv(p->rdp_uv,3,rdp->uv);
            glUniform4fv(p->rdp_rgba,3,rdp->rgba);glUniform1ui(p->rdp_hi,rdp->other_h);
            glUniform1ui(p->rdp_lo,rdp->other_l);
            glUniform4i(p->rdp_control,rdp->depth_compare,rdp->depth_write,rdp->affine,rdp->dz_exp);
            uniform_color(r,p->rdp_blend_color,rdp->blend_color);
            r->stats.uniform_updates+=6;
        }
        if(resident_decal)sample_texture(r,2,source);
        if(resident_decal==RG64_DEPTH_RECEIVER_DECAL){
            Image *scratch=find_image(r->depths,source);
            if(!scratch||!scratch->receiver_dz)return 0;
            sample_texture(r,3,scratch->receiver_dz);
        }
    }else{
        use_program(r,r->program);
        int affine=!!s->affine_shade;
        if(r->basic_affine!=affine){uniform1(r,r->affine_shade,affine);r->basic_affine=affine;}
        sample_texture(r,0,s->texture?s->texture:r->white);
    }
    /* Only init_gl binds this VAO/VBO. Append instead of overwriting range
     * zero while queued draws may still consume it. Orphan on wrap/growth;
     * the driver retains old stores until pending draws finish. */
    uint64_t vertex_started=r->shader_metrics?profile_clock():0;
    const size_t minimum=STREAM_VERTICES*sizeof *v;
    size_t offset=r->stream_used;
    int reused=0;
    unsigned slot=0;uint64_t fingerprint=0;
    int cacheable=r->vertex_shadow&&bytes<=minimum&&r->capacity<=minimum;
    if(cacheable){
        fingerprint=vertex_fingerprint(v,bytes);
        slot=(unsigned)fingerprint&511u;
        if(r->vertex_resident[slot].bytes==bytes&&r->vertex_resident[slot].fingerprint==fingerprint){
            size_t old=r->vertex_resident[slot].offset;
            if(old<=r->stream_used&&bytes<=r->stream_used-old&&
               !memcmp(r->vertex_shadow+old,v,bytes)){offset=old;reused=1;}
        }
    }
    if(!reused){
        if(bytes>r->capacity||bytes>r->capacity-r->stream_used||
           r->stream_used/sizeof *v>(size_t)INT_MAX-count){
            if(bytes>r->capacity)r->capacity=bytes>minimum?bytes:minimum;
            glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)r->capacity,NULL,GL_STREAM_DRAW);
            r->stream_used=0;r->stats.vertex_orphans++;
            if(r->vertex_shadow)memset(r->vertex_resident,0,sizeof r->vertex_resident);
        }
        offset=r->stream_used;
        glBufferSubData(GL_ARRAY_BUFFER,(GLintptr)offset,(GLsizeiptr)bytes,v);
        if(cacheable&&r->capacity<=minimum){
            memcpy(r->vertex_shadow+offset,v,bytes);
            r->vertex_resident[slot].offset=offset;r->vertex_resident[slot].bytes=bytes;
            r->vertex_resident[slot].fingerprint=fingerprint;
        }
        if(r->shader_metrics)r->vertex_uploaded_bytes+=bytes;
    }
    if(r->shader_metrics)r->vertex_upload_ns+=profile_elapsed(vertex_started);
    rg64_state draw_state=*s;
    if(memory_blend||rdp)draw_state.blend=0; /* shader already blended */
    if(rdp)draw_state.depth_test=0; /* shader performed the RDP comparison */
    apply_draw_state(r,&draw_state);
    /* A second output is enabled only on real depth-writing draws. The
     * same fragment/depth tests therefore govern both Z and its DZ code.
     * R8 metadata output has alpha=1, so ordinary SRC_ALPHA blending replaces
     * its value even when the visible color is translucent. */
    if(!attach_aux(r,dz,cv))return 0;
    /* Draw on the same color target, viewport and scissor. Removing the
     * depth attachment (rather than merely disabling the depth test)
     * avoids the GLES texture/framebuffer feedback loop. Ordered commands
     * make the preceding depth writes visible without a CPU wait. */
    if(direct){
        uint64_t ts=r->shader_metrics?profile_clock():0;
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,0,0);
        GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        int valid=gl_ok(r,"detach direct decal depth");
        if(r->shader_metrics)r->direct_decal_attach_ns+=profile_elapsed(ts);
        if(status!=GL_FRAMEBUFFER_COMPLETE||!valid){
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,r->active_depth,0);
            r->failed=1;return 0;
        }
    }
    int timed=r->gpu_timer.enabled&&rg64_gpu_timer_begin(&r->gpu_timer,RG64_TIMER_DRAW);
    glDrawArrays(GL_TRIANGLES,(GLint)(offset/sizeof *v),(GLsizei)count);
    if(timed)rg64_gpu_timer_end(&r->gpu_timer);
    if(direct){
        uint64_t ts=r->shader_metrics?profile_clock():0;
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,r->active_depth,0);
        GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        int valid=gl_ok(r,"restore direct decal depth");
        if(r->shader_metrics){
            r->direct_decal_attach_ns+=profile_elapsed(ts);
            r->direct_decal_batches++;
        }
        if(status!=GL_FRAMEBUFFER_COMPLETE||!valid){r->failed=1;return 0;}
    }
    if(dz||cv)detach_aux(dz,cv);
    if(s->depth_write&&(r->active_depth==r->decal_source||r->active_depth==r->decal_scratch))r->decal_source=0;
    if(reused){r->vertex_reuses++;r->vertex_reused_bytes+=bytes;}
    else r->stream_used+=bytes;
    /* A failed upload/draw can leave partially changed GL state or
     * undefined vertex storage. Do not reuse it on an immediate retry.
     * Shader creation/link failures returned earlier and remain retryable. */
    if(!gl_ok(r,"draw triangles")){r->failed=1;return 0;}
    r->stats.draw_calls++;r->stats.triangles+=rdp?1:count/3;if(!reused)r->stats.upload_bytes+=bytes;
    if(r->profiling)r->profile.draw_driver_ns+=profile_elapsed(started);
    return 1;
}
/* Refresh an immutable depth snapshot for the complete ordered batch.
 * The region cache is valid only for one source generation; all existing
 * depth mutation boundaries reset decal_source. Expanding the rectangle
 * recopies its union: no holes can be mistaken for valid pixels. */
static int ensure_decal_snapshot(rg64 *r,CopyRect needed){
    if(r->decal_source==r->active_depth&&contains_rect(r->decal_valid,needed))return 1;
    Image *scratch=find_image(r->depths,r->decal_scratch);
    if(scratch&&(scratch->width!=r->width||scratch->height!=r->height)){
        if(!rg64_depth_delete(r,r->decal_scratch))return 0;
        r->decal_scratch=0;
    }
    if(!r->decal_scratch)r->decal_scratch=rg64_depth_create(r,r->width,r->height);
    if(!r->decal_scratch)return 0;
    if(r->decal_source==r->active_depth)needed=union_rect(r->decal_valid,needed);
    if(!copy_depth_rect(r,r->decal_scratch,r->active_depth,&needed))return 0;
    r->decal_source=r->active_depth;r->decal_valid=needed;r->decal_depth_blits++;
    if(r->shader_metrics)r->decal_snapshot_bytes+=rect_pixels(needed)*(r->receiver_dz?4u:3u);
    return 1;
}
static int ensure_blend_scratch(rg64 *r){
    Image *scratch=find_image(r->colors,r->blend_scratch);
    if(scratch&&(scratch->width!=r->width||scratch->height!=r->height)){
        if(!rg64_color_delete(r,r->blend_scratch))return 0;
        r->blend_scratch=0;
    }
    if(!r->blend_scratch)r->blend_scratch=rg64_color_create(r,r->width,r->height);
    return r->blend_scratch!=0;
}
static int ensure_rdp_resources(rg64 *r){
    if(!ensure_blend_scratch(r))return 0;
    if(r->coverage_snapshot&&(r->coverage_width!=r->width||r->coverage_height!=r->height)){
        delete_texture(r,r->coverage_snapshot);r->coverage_snapshot=0;
    }
    if(!r->coverage_snapshot){
        r->coverage_snapshot=alloc_receiver_dz(r,r->width,r->height);
        if(!r->coverage_snapshot)return 0;
        r->coverage_width=r->width;r->coverage_height=r->height;
    }
    if(!r->divider_lut){
        uint8_t *lut=malloc(32768);
        if(!lut)return 0;
        rg64_rdp_divider(lut);
        GLuint id=alloc_receiver_dz(r,2048,16);
        if(id){
            bind_texture(r,0,id);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,2048,16,GL_RED,GL_UNSIGNED_BYTE,lut);
            if(!gl_ok(r,"upload divider LUT")){delete_texture(r,id);id=0;}
        }
        free(lut);if(!id)return 0;
        r->divider_lut=id;
    }
    return 1;
}
int rg64_draw_rdp_triangle(rg64 *r,const rg64_state *s,const rg64_material *m,
                           const rg64_vertex v[3],uint32_t high,uint32_t low,const uint8_t blend[4]){
    if(!r||!r->coverage_enabled||!r->active_color||!m||!valid_draw(r,s,m,v,3)||
       ((s->depth_test||s->depth_write)&&(!r->sampled_depth||!r->active_depth)))return 0;
    Rg64RdpPrimitive p;int setup=rg64_rdp_setup(&p,r->width,r->height,s,v,high,low,blend);
    if(setup!=1)return setup==2;
    if(!rg64_flush(r))return 0;
    Image *c=find_image(r->colors,r->active_color);
    if(!c||!ensure_coverage(r,c)||!ensure_rdp_resources(r))return 0;
    CopyRect b=draw_bounds(r,v,3);
    /* GPU-local ordered snapshot. Each primitive sees previous writes,
     * not the contents of a color/coverage attachment it is writing. */
    if(!copy_color_rect(r,r->blend_scratch,r->active_color,&b)||
       !copy_aux_rect(r,r->coverage_snapshot,c->coverage,b,b)||
       (s->depth_test&&!ensure_decal_snapshot(r,b))){r->failed=1;return 0;}
    if(r->shader_metrics){r->rdp_coverage_blits++;r->rdp_snapshot_pixels+=rect_pixels(b);}
    /* Draw a conservative integer-aligned rectangle instead of relying
     * on the implementation's single center sample. Shader coverage
     * determines which pixels actually write, including edge-only pixels. */
    const int xs[6]={b.x0,b.x1,b.x1,b.x0,b.x1,b.x0};
    const int ys[6]={b.y0,b.y0,b.y1,b.y0,b.y1,b.y1};
    rg64_vertex quad[6]={0};
    for(unsigned i=0;i<6;i++){
        quad[i].position[0]=2.f*xs[i]/r->width-1.f;
        quad[i].position[1]=2.f*ys[i]/r->height-1.f;quad[i].position[3]=1.f;
    }
    if(!draw_one(r,s,m,quad,6,0,0,&p)){r->failed=1;return 0;}
    if(r->shader_metrics)r->rdp_draws++;
    return 1;
}
/* Read/modify/write must observe the destination before each primitive,
 * including overlapping triangles in a single submitted batch. The
 * ordinary GLES path still batches unchanged. This diagnostic path
 * copies only on explicit opt-in and never samples an attached color. */
static int draw_now(rg64 *r,const rg64_state *s,const rg64_material *m,const rg64_vertex *v,size_t count,int resident_decal){
    if(!valid_draw(r,s,m,v,count))return 0;
    if(resident_decal&&!r->decal_direct&&r->decal_region&&
       !ensure_decal_snapshot(r,draw_bounds(r,v,count)))return 0;
    if(!m||!s->blend||!r->material_memory_blend)
        return draw_one(r,s,m,v,count,resident_decal,0,NULL);
    if(!r->active_color||!r->color_quantization)return 0;
    if(!ensure_blend_scratch(r))return 0;
    for(size_t i=0;i<count;i+=3){
        uint64_t started=r->shader_metrics?profile_clock():0;
        CopyRect b=r->memory_blend_region?draw_bounds(r,v+i,3):full_rect(r->width,r->height);
        if(!copy_color_rect(r,r->blend_scratch,r->active_color,&b)){r->failed=1;return 0;}
        if(r->shader_metrics){
            r->memory_blend_copies++;r->memory_blend_bytes+=rect_pixels(b)*4u;
            r->memory_blend_copy_ns+=profile_elapsed(started);
        }
        if(!draw_one(r,s,m,v+i,3,resident_decal,1,NULL)){r->failed=1;return 0;}
    }
    return 1;
}
/* Compare semantic fields, not struct padding. Never reorder primitives. */
static int state_equal(const rg64_state *a,const rg64_state *b){
    return a->depth_test==b->depth_test&&a->depth_write==b->depth_write&&
           a->blend==b->blend&&a->texture==b->texture&&a->affine_shade==b->affine_shade;
}
static int tile_equal(const rg64_tile *a,const rg64_tile *b){
    return a->mode==b->mode&&(!a->mode||(a->cms==b->cms&&a->cmt==b->cmt&&
        a->masks==b->masks&&a->maskt==b->maskt&&a->shifts==b->shifts&&a->shiftt==b->shiftt&&
        a->uls==b->uls&&a->ult==b->ult&&a->clip_width==b->clip_width&&a->clip_height==b->clip_height));
}
static int material_equal(const rg64_material *a,const rg64_material *b){
    return a->combine_w0==b->combine_w0&&a->combine_w1==b->combine_w1&&
           a->cycles==b->cycles&&a->texture1==b->texture1&&
           !memcmp(a->primitive,b->primitive,4)&&!memcmp(a->environment,b->environment,4)&&
           a->lod_fraction==b->lod_fraction&&a->primitive_lod_fraction==b->primitive_lod_fraction&&
           a->alpha_compare==b->alpha_compare&&a->alpha_threshold==b->alpha_threshold&&
           a->coverage_times_alpha==b->coverage_times_alpha&&
           a->fog_blend==b->fog_blend&&!memcmp(a->fog_color,b->fog_color,4)&&
           a->opaque_after_alpha_test==b->opaque_after_alpha_test&&
           tile_equal(&a->tile[0],&b->tile[0])&&tile_equal(&a->tile[1],&b->tile[1]);
}
static int flush_pending(rg64 *r,int reason){
    if(!context_current(r)||r->failed)return 0;
    if(!r->active_color&&!drawable_current(r))return 0;
    if(!r->batch_count)return 1;
    size_t n=r->batch_count;r->batch_count=0;
    r->stats.batch_flushes++;
    if(reason==FLUSH_STATE)r->stats.flush_state++;
    else if(reason==FLUSH_CAPACITY)r->stats.flush_capacity++;
    else r->stats.flush_boundary++;
    if(!draw_now(r,&r->batch_state,r->batch_has_material?&r->batch_material:NULL,r->batch,n,r->batch_resident_decal)){
        r->failed=1;return 0;
    }
    return 1;
}
int rg64_flush(rg64 *r){return flush_pending(r,FLUSH_BOUNDARY);}
int rg64_set_material_quantization(rg64 *r,unsigned mode){
    if(!r||r->failed||mode>RG64_COLOR_DITHER_BAYER)return 0;
    if(r->color_quantization==mode)return 1;
    if(!rg64_flush(r))return 0;
    r->color_quantization=mode;return 1;
}
int rg64_set_material_memory_blend(rg64 *r,int enabled){
    if(!r||r->failed||(enabled!=0&&enabled!=1))return 0;
    if(r->material_memory_blend==enabled)return 1;
    if(!rg64_flush(r))return 0;
    r->material_memory_blend=enabled;return 1;
}
int rg64_get_stats(const rg64 *r,rg64_stats *out){
    if(!r||!out)return 0;
    *out=r->stats;return 1;
}
/* Normalize only state proven unread by the generated shader. This
 * avoids breaking an ordered batch for a dead bank or unused tile ID.
 * A one-entry CPU dependency cache avoids decoding every triangle. */
static void canonical_batch(rg64 *r,rg64_state *s,rg64_material *m){
    m->combine_w0&=0xffffffu;
    if(m->cycles==1){m->combine_w0&=0x1ffu;m->combine_w1&=0x0ffc01ffu;}
    if(r->dependency_w0!=m->combine_w0||r->dependency_w1!=m->combine_w1||r->dependency_cycles!=m->cycles){
        r->dependency_w0=m->combine_w0;r->dependency_w1=m->combine_w1;r->dependency_cycles=m->cycles;
        r->dependency_mask=rg64_material_texture_mask(m);
    }
    if(!(r->dependency_mask&1u)){s->texture=0;m->tile[0]=(rg64_tile){0};}
    if(!(r->dependency_mask&2u)){m->texture1=0;m->tile[1]=(rg64_tile){0};}
}
static int submit(rg64 *r,const rg64_state *s,const rg64_material *m,const rg64_vertex *v,size_t count,int resident_decal){
    if(!valid_draw(r,s,m,v,count))return 0;
    rg64_state normalized_state;
    rg64_material normalized_material;
    if(r->batch_canonical&&m){
        normalized_state=*s;normalized_material=*m;
        canonical_batch(r,&normalized_state,&normalized_material);
        s=&normalized_state;m=&normalized_material;
    }
    if(r->batch_count){
        /* Preserve original comparison order and never reorder draws. */
        int decal=resident_decal!=r->batch_resident_decal;
        int state=!decal&&!state_equal(s,&r->batch_state);
        int material=!decal&&!state&&(!!m!=r->batch_has_material||
            (m&&!material_equal(m,&r->batch_material)));
        if(decal||state||material){
            if(r->shader_metrics){
                r->batch_break_decal+=decal;r->batch_break_state+=state;r->batch_break_material+=material;
            }
            if(!flush_pending(r,FLUSH_STATE))return 0;
        }
    }
    while(count){
        if(!r->batch_count){
            r->batch_state=*s;r->batch_has_material=!!m;r->batch_resident_decal=resident_decal;
            if(m)r->batch_material=*m;
        }
        size_t space=BATCH_VERTICES-r->batch_count,n=count<space?count:space;
        memcpy(r->batch+r->batch_count,v,n*sizeof *v);
        r->batch_count+=n;v+=n;count-=n;
        if(r->batch_count==BATCH_VERTICES&&!flush_pending(r,FLUSH_CAPACITY))return 0;
    }
    return 1;
}
int rg64_submit(rg64 *r,const rg64_state *s,const rg64_vertex *v,size_t count){
    return submit(r,s,NULL,v,count,0);
}
int rg64_submit_material(rg64 *r,const rg64_state *s,const rg64_material *m,const rg64_vertex *v,size_t count){
    return m&&submit(r,s,m,v,count,0);
}
int rg64_submit_resident_decal(rg64 *r,const rg64_state *s,const rg64_material *m,
                               const rg64_vertex *v,size_t count){
    if(!m||!valid_draw(r,s,m,v,count)||!r->sampled_depth||!r->active_depth||
       !s->depth_test||s->depth_write)return 0;
    /* A queued depth-writing batch may not have invalidated the snapshot
       yet. Flush it before testing the cached source; preserve decal runs. */
    if(r->batch_count&&r->batch_state.depth_write&&!rg64_flush(r))return 0;
    if(!r->decal_direct&&!r->decal_region&&
       !ensure_decal_snapshot(r,full_rect(r->width,r->height)))return 0;
    rg64_state candidate=*s;candidate.depth_test=0;
    return submit(r,&candidate,m,v,count,r->receiver_dz?RG64_DEPTH_RECEIVER_DECAL:RG64_DEPTH_RESIDENT);
}
uint64_t rg64_decal_depth_blits(const rg64 *r){return r?r->decal_depth_blits:0;}
int rg64_draw(rg64 *r,const rg64_state *s,const rg64_vertex *v,size_t count){
    return valid_draw(r,s,NULL,v,count)&&rg64_flush(r)&&draw_now(r,s,NULL,v,count,0);
}
int rg64_draw_material(rg64 *r,const rg64_state *s,const rg64_material *m,const rg64_vertex *v,size_t count){
    return m&&valid_draw(r,s,m,v,count)&&rg64_flush(r)&&draw_now(r,s,m,v,count,0);
}
int rg64_present_layer(rg64 *r,uint32_t src,int x,int y,int w,int h,int linear){
    if(!r||!find_image(r->colors,src)||x<0||y<0||w<=0||h<=0||
       (linear!=0&&linear!=1)||x>r->surface_width||w>r->surface_width-x||
       y>r->surface_height||h>r->surface_height-y||
       eglGetCurrentContext()!=r->context||eglGetCurrentSurface(EGL_DRAW)!=r->surface||
       !rg64_flush(r))return 0;
    return present_texture(r,src,x,y,w,h,linear,0);
}
int rg64_read_color_rgba(rg64 *r,uint32_t color,void *pixels,size_t size){
    Image *im=r?find_image(r->colors,color):NULL;
    if(!im||!pixels||(size_t)im->width>SIZE_MAX/4/(size_t)im->height||
       size<(size_t)im->width*im->height*4||!rg64_flush(r))return 0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,r->copy_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    int ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if(ok)glReadPixels(0,0,im->width,im->height,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(!gl_ok(r,"diagnostic color image read")||!ok)return 0;
    r->stats.readbacks++;return 1;
}
int rg64_read_coverage(rg64 *r,uint32_t color,int x,int y,uint32_t *value){
    Image *im=r?find_image(r->colors,color):NULL;
    if(!im||!value||x<0||y<0||x>=im->width||y>=im->height||!rg64_flush(r))return 0;
    *value=UINT32_MAX;
    if(!im->coverage)return 1;
    uint8_t p[4]={0};
    glBindFramebuffer(GL_READ_FRAMEBUFFER,r->copy_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,im->coverage,0);
    int ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if(ok)glReadPixels(x,im->height-1-y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,p);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    glBindFramebuffer(GL_FRAMEBUFFER,r->active_color?r->target_fbo:0);
    if(!gl_ok(r,"diagnostic coverage read")||!ok)return 0;
    unsigned code=(p[0]*16u+127u)/255u;
    if(code>0&&code<=8)*value=code-1;
    r->stats.readbacks++;return 1;
}
int rg64_read_region_rgba(rg64 *r,int x,int y,int w,int h,void *pixels,size_t size){
    if(!r||!pixels||x<0||y<0||w<=0||h<=0||x>r->width||w>r->width-x||
       y>r->height||h>r->height-y||(size_t)w>SIZE_MAX/4/(size_t)h||
       size<(size_t)w*h*4||!rg64_flush(r))return 0;
    glReadPixels(x,r->height-y-h,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    if(!gl_ok(r,"diagnostic region read"))return 0;
    r->stats.readbacks++;return 1;
}
int rg64_read_rgba(rg64 *r,void *pixels,size_t size){
    if(!r||!pixels||(size_t)r->width>SIZE_MAX/4/(size_t)r->height||size<(size_t)r->width*r->height*4)return 0;
    if(!rg64_flush(r))return 0;
    glReadPixels(0,0,r->width,r->height,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    if(!gl_ok(r,"read RGBA"))return 0;
    r->stats.readbacks++;return 1;
}
int rg64_read_pixel(rg64 *r,int x,int y,uint8_t rgba[4]){
    if(!r||!rgba||x<0||y<0||x>=r->width||y>=r->height||!rg64_flush(r))return 0;
    glReadPixels(x,r->height-1-y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    if(renderer_error(r)!=GL_NO_ERROR)return 0;
    r->stats.readbacks++;return 1;
}
int rg64_wait_idle(rg64 *r){
    if(!rg64_flush(r))return 0;
    glFinish();
    return renderer_error(r)==GL_NO_ERROR;
}
const char *rg64_gpu_name(rg64 *r){return context_current(r)&&!r->failed?(const char *)glGetString(GL_RENDERER):NULL;}
