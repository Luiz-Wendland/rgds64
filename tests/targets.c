#include "rgds64.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *dump;
static int direct_mode(void){const char *v=getenv("RG64_DECAL_DIRECT");return v&&!strcmp(v,"1");}
static uint64_t expected_blits(unsigned n){return direct_mode()?0:n;}

#define CHECK(x) do {if(!(x)){fprintf(stderr,"failed at %d: %s\n",__LINE__,#x);goto done;}}while(0)
static void triangle(rg64_vertex v[3],float z,const uint8_t color[4]){
    const float pos[3][2]={{-1,-1},{3,-1},{-1,3}};
    for(int i=0;i<3;++i){
        v[i]=(rg64_vertex){.position={pos[i][0],pos[i][1],z,1},.uv={0.5f,0.5f}};
        memcpy(v[i].rgba,color,4);
    }
}
static int pixel(rg64 *r,int width,int height,int x,int y,const uint8_t want[4]){
    uint8_t p[8*8*4];
    if(width*height>64||!rg64_read_rgba(r,p,sizeof p))return 0;
    if(dump&&fwrite(p,4,(size_t)width*height,dump)!=(size_t)width*height)return 0;
    const uint8_t *got=p+(y*width+x)*4;
    if(memcmp(got,want,4)){
        fprintf(stderr,"pixel %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u\n",
            x,y,got[0],got[1],got[2],got[3],want[0],want[1],want[2],want[3]);return 0;
    }
    return 1;
}
/* Verify borrowed context ownership and GPU-only presentation on a
 * caller-owned pbuffer before a real SDL/KMS drawable is available. */
static int borrowed_context(void){
    int rc=1;
    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLContext context=EGL_NO_CONTEXT,other=EGL_NO_CONTEXT;
    EGLSurface surface=EGL_NO_SURFACE,replacement=EGL_NO_SURFACE;
    rg64 *r=NULL;
    if(display==EGL_NO_DISPLAY||!eglInitialize(display,NULL,NULL))return 0;
    EGLConfig config;EGLint n=0;
    const EGLint cfg[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_DEPTH_SIZE,24,EGL_NONE};
    const EGLint pb[]={EGL_WIDTH,8,EGL_HEIGHT,8,EGL_NONE};
    const EGLint ctx[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    CHECK(eglBindAPI(EGL_OPENGL_ES_API));
    CHECK(eglChooseConfig(display,cfg,&config,1,&n)&&n);
    surface=eglCreatePbufferSurface(display,config,pb);CHECK(surface!=EGL_NO_SURFACE);
    context=eglCreateContext(display,config,EGL_NO_CONTEXT,ctx);CHECK(context!=EGL_NO_CONTEXT);
    CHECK(eglMakeCurrent(display,surface,surface,context));
    char err[1024];r=rg64_attach_current(8,8,err,sizeof err);
    if(!r)fprintf(stderr,"%s\n",err);
    CHECK(r);
    rg64 *conflict=rg64_create(8,8,err,sizeof err);
    if(conflict){rg64_destroy(conflict);CHECK(0);}
    CHECK(eglGetCurrentContext()==context);
    rg64 *duplicate=rg64_attach_current(8,8,err,sizeof err);
    if(duplicate){rg64_destroy(duplicate);CHECK(0);}
    /* The duplicate attempt cannot modify the original GL state. */
    CHECK(eglGetCurrentContext()==context&&glGetError()==GL_NO_ERROR);
    uint32_t color=rg64_color_create(r,4,4);CHECK(color);
    const uint8_t red[4]={255,0,0,255},black[4]={0,0,0,255};
    const float clear[4]={1,0,0,1};
    CHECK(rg64_bind_target(r,color,0)&&rg64_begin(r,clear));
    CHECK(rg64_scissor(r,0,0,1,1));
    CHECK(!rg64_present_color(r,color,7,0,2,4,0));
    CHECK(rg64_present_color(r,color,2,1,4,4,0));
    rg64_stats stats;CHECK(rg64_get_stats(r,&stats)&&stats.present_blits==1&&stats.readbacks==0);
    /* Source target and its scissor survive presentation. */
    const float blue_clear[4]={0,0,1,1};
    const uint8_t blue[4]={0,0,255,255};
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,blue_clear,1.f));
    CHECK(pixel(r,4,4,0,3,blue)&&pixel(r,4,4,2,2,red));
    CHECK(rg64_bind_target(r,0,0));
    CHECK(pixel(r,8,8,2,6,red)&&pixel(r,8,8,5,3,red));
    CHECK(pixel(r,8,8,1,6,black)&&pixel(r,8,8,2,2,black));
    /* Force a new surface on the same EGL context; the texture and
       renderer state must survive without reattaching the context. */
    replacement=eglCreatePbufferSurface(display,config,pb);CHECK(replacement!=EGL_NO_SURFACE);
    const uint8_t queued_color[4]={0,255,0,255};
    rg64_vertex queued[3];triangle(queued,0,queued_color);
    const rg64_state plain={0};
    CHECK(rg64_submit(r,&plain,queued,3));
    CHECK(eglMakeCurrent(display,replacement,replacement,context));
    int dw=0,dh=0;
    CHECK(!rg64_refresh_drawable(r,&dw,&dh)&&!rg64_flush(r));
    CHECK(eglMakeCurrent(display,surface,surface,context));
    CHECK(rg64_flush(r)&&pixel(r,8,8,4,4,queued_color));
    CHECK(eglMakeCurrent(display,replacement,replacement,context));
    CHECK(rg64_refresh_drawable(r,&dw,&dh)&&dw==8&&dh==8);
    CHECK(rg64_set_present_mode(r,RG64_PRESENT_TEXTURE));
    CHECK(rg64_bind_target(r,color,0)&&rg64_begin(r,clear));
    CHECK(rg64_scissor(r,0,0,1,1));
    CHECK(rg64_present_color(r,color,2,1,4,4,0));
    CHECK(rg64_get_stats(r,&stats)&&stats.present_blits==1&&stats.present_draws==1);
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,blue_clear,1.f));
    CHECK(pixel(r,4,4,0,3,blue)&&pixel(r,4,4,2,2,red));
    CHECK(rg64_bind_target(r,0,0));
    CHECK(pixel(r,8,8,2,6,red)&&pixel(r,8,8,5,3,red));
    CHECK(pixel(r,8,8,1,6,black)&&pixel(r,8,8,2,2,black));
    CHECK(rg64_present_color(r,color,0,0,8,8,1));
    CHECK(pixel(r,8,8,0,7,blue)&&pixel(r,8,8,7,0,red));
    /* Lower layer must not clear or overwrite the already-composed top. */
    uint32_t layer=rg64_color_create(r,4,4);CHECK(layer);
    CHECK(rg64_bind_target(r,layer,0)&&rg64_begin(r,blue_clear));
    CHECK(rg64_bind_target(r,0,0));
    CHECK(rg64_present_color(r,color,0,0,8,4,0));
    CHECK(rg64_present_layer(r,layer,0,4,8,4,0));
    CHECK(pixel(r,8,8,7,7,red)&&pixel(r,8,8,7,0,blue));
    uint8_t upper[8*4*4],source[4*4*4];
    CHECK(rg64_read_region_rgba(r,0,0,8,4,upper,sizeof upper));
    CHECK(rg64_read_color_rgba(r,color,source,sizeof source));
    CHECK(!memcmp(upper+4*(8*3+7),red,4)&&!memcmp(source+4*15,red,4));
    CHECK(pixel(r,8,8,7,0,blue));
    CHECK(rg64_color_delete(r,layer));
    CHECK(rg64_resize_drawable(r,8,8));
    /* Ordinary texture ownership must be released even when the external
       context outlives RGDS64. */
    uint32_t texture=rg64_texture_create(r,1,1,red);CHECK(texture);
    rg64_destroy(r);r=NULL;
    CHECK(eglGetCurrentContext()==context&&eglGetCurrentSurface(EGL_DRAW)==replacement);
    CHECK(!glIsTexture(texture)&&!glIsTexture(color));
    CHECK(eglSwapBuffers(display,replacement));
    /* Independent borrowed contexts may share EGLDisplay, not GL names.
     * Misbound operations must not mutate the other context. */
    r=rg64_attach_current(8,8,err,sizeof err);CHECK(r);
    other=eglCreateContext(display,config,EGL_NO_CONTEXT,ctx);CHECK(other!=EGL_NO_CONTEXT);
    CHECK(eglMakeCurrent(display,surface,surface,other));
    CHECK(!rg64_flush(r)&&!rg64_begin(r,clear)&&!rg64_texture_create(r,1,1,red));
    CHECK(glGetError()==GL_NO_ERROR);
    CHECK(eglMakeCurrent(display,replacement,replacement,context));
    CHECK(rg64_begin(r,clear)&&rg64_submit(r,&plain,queued,3));
    /* Model platform notification of irrecoverable loss. No attempt to
     * replay queued work or delete old GL names in a replacement. */
    rg64_abandon_context(r);
    CHECK(!rg64_flush(r)&&!rg64_begin(r,clear));
    CHECK(eglMakeCurrent(display,surface,surface,other));
    rg64_destroy(r);r=NULL;
    CHECK(eglDestroyContext(display,context));context=EGL_NO_CONTEXT;
    r=rg64_attach_current(8,8,err,sizeof err);CHECK(r);
    CHECK(rg64_begin(r,blue_clear)&&pixel(r,8,8,4,4,blue));
    rg64_destroy(r);r=NULL;
    CHECK(eglGetCurrentContext()==other&&glGetError()==GL_NO_ERROR);
    rc=0;
done:
    if(r)rg64_destroy(r);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    if(context!=EGL_NO_CONTEXT)eglDestroyContext(display,context);
    if(other!=EGL_NO_CONTEXT)eglDestroyContext(display,other);
    if(replacement!=EGL_NO_SURFACE)eglDestroySurface(display,replacement);
    if(surface!=EGL_NO_SURFACE)eglDestroySurface(display,surface);
    eglTerminate(display);
    return rc==0;
}
static int resident_decal_lifetime(void){
    char err[512];
    rg64 *r=rg64_create(4,4,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);return 0;}
    int rc=1;
    const uint8_t red[4]={255,0,0,255},green[4]={0,255,0,255},blue[4]={0,0,255,255};
    const float blue_bg[4]={0,0,1,1};
    const rg64_state receiver={.depth_test=1,.depth_write=1},decal={.depth_test=1};
    const rg64_material shade={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u};
    rg64_vertex v[3];
    CHECK(rg64_enable_sampled_depth(r));
    uint32_t c=rg64_color_create(r,4,4),z=rg64_depth_create(r,4,4);
    CHECK(c&&z&&rg64_bind_target(r,c,z)&&rg64_begin(r,blue_bg));
    /* Cleared Z is not a receiver. */
    triangle(v,0.f,red);
    CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue)&&rg64_decal_depth_blits(r)==expected_blits(1));
    /* New queued receiver invalidates the snapshot before the next decal,
       even across no target bind or explicit caller flush. */
    triangle(v,.25f,blue);CHECK(rg64_submit(r,&receiver,v,3));
    triangle(v,.25f,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,red)&&rg64_decal_depth_blits(r)==expected_blits(2));
    triangle(v,-.25f,blue);CHECK(rg64_submit(r,&receiver,v,3));
    triangle(v,.25f,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue));
    triangle(v,-.25f,green);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,green)&&rg64_decal_depth_blits(r)==expected_blits(3));
    /* A depth-only clear must invalidate even though color is untouched. */
    CHECK(rg64_clear(r,RG64_CLEAR_DEPTH,NULL,1.f));
    triangle(v,-.25f,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,green)&&rg64_decal_depth_blits(r)==expected_blits(4));
    /* CPU-owned depth upload and a GPU copy must also refresh the snapshot. */
    uint32_t at_half[16];for(unsigned i=0;i<16;i++)at_half[i]=0x80000000u;
    CHECK(rg64_depth_upload(r,z,at_half,16));
    triangle(v,0.f,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,red)&&rg64_decal_depth_blits(r)==expected_blits(5));
    uint32_t other_z=rg64_depth_create(r,4,4);
    for(unsigned i=0;i<16;i++)at_half[i]=0x40000000u;
    CHECK(other_z&&rg64_depth_upload(r,other_z,at_half,16)&&rg64_copy_depth(r,z,other_z));
    triangle(v,0.f,blue);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,red)&&rg64_decal_depth_blits(r)==expected_blits(6));
    uint32_t depth_before=0,depth_after=0;
    CHECK(rg64_read_depth18(r,z,1,1,&depth_before));
    triangle(v,-.5f,green);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,green)&&rg64_decal_depth_blits(r)==expected_blits(6));
    /* Both implementations must preserve the actual depth contents and
     * reattach the depth target before any ordinary depth operation. */
    CHECK(rg64_read_depth18(r,z,1,1,&depth_after)&&depth_before==depth_after);
    CHECK(rg64_clear(r,RG64_CLEAR_DEPTH,NULL,1.f));
    CHECK(rg64_read_depth18(r,z,1,1,&depth_after)&&depth_after==262143u);
    rc=0;
done:
    rg64_destroy(r);
    return rc==0;
}
/* Full-screen receiver with a controllable Z18 gradient. On a 4x4 target
 * the first covered pixel has x=0.5 and the sample at x=1 has x=1.5. */
static void receiver_plane(rg64_vertex v[3],unsigned at_x1,unsigned dx,const uint8_t rgba[4]){
    triangle(v,0.f,rgba);
    const float base=(float)at_x1-1.5f*(float)dx;
    for(unsigned i=0;i<3;i++){
        float z=base+(i==1?8.f*(float)dx:0.f);
        v[i].position[2]=2.f*(z/262143.f)-1.f;
    }
}
static int receiver_dz_semantics(int enhanced){
    char error[512];rg64 *r=rg64_create(4,4,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 0;}
    int rc=1;
    const uint8_t blue[4]={0,0,255,255},red[4]={255,0,0,255},transparent[4]={255,0,0,0};
    const float bg[4]={0,0,1,1};
    const rg64_state writer={.depth_test=1,.depth_write=1},decal={.depth_test=1};
    const rg64_material shade={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u};
    rg64_vertex v[3];rg64_material reject=shade;
    reject.alpha_compare=1;reject.alpha_threshold=128;
    CHECK(rg64_enable_sampled_depth(r));
    uint32_t c=rg64_color_create(r,4,4),z=rg64_depth_create(r,4,4),z2=rg64_depth_create(r,4,4);
    CHECK(c&&z&&z2&&rg64_bind_target(r,c,z)&&rg64_begin(r,bg));
    /* Same flat incoming decal, different receiver gradient. The old
     * incoming-only window rejects both; known slope admits the offset. */
    receiver_plane(v,200000,128,blue);CHECK(rg64_submit_material(r,&writer,&shade,v,3));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,enhanced?red:blue));
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
    receiver_plane(v,201536,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue)); /* safety cap, not unlimited coplanarity */
    /* Failed depth and alpha tests must not replace metadata. */
    receiver_plane(v,201536,0,blue);CHECK(rg64_submit(r,&writer,v,3));
    receiver_plane(v,199900,0,transparent);CHECK(rg64_submit_material(r,&writer,&reject,v,3));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,enhanced?red:blue));
    /* A logical depth copy must carry DZ independently from color. */
    CHECK(rg64_copy_depth(r,z2,z)&&rg64_bind_target(r,c,z2));
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,enhanced?red:blue));
    /* Scissored clear forgets only the touched receiver metadata. */
    CHECK(rg64_scissor(r,0,0,2,4));
    CHECK(rg64_clear(r,RG64_CLEAR_DEPTH,NULL,200000.f/262143.f));
    CHECK(rg64_bind_target(r,c,z2)&&rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue)&&pixel(r,4,4,2,1,enhanced?red:blue));
    /* CPU import has no hidden bits/DZ; it must not inherit stale slope. */
    uint32_t samples[16];for(unsigned i=0;i<16;i++)samples[i]=(uint32_t)(200000.0/262143.0*4294967295.0);
    CHECK(rg64_depth_upload(r,z2,samples,16)&&rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,2,1,blue));
    /* A newly written flat near surface must not retain an old slope. */
    CHECK(rg64_begin(r,bg));
    receiver_plane(v,200000,0,blue);CHECK(rg64_submit(r,&writer,v,3));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue));
    /* A blended depth writer uses the same Z test and replaces the R8
     * metadata (its separate fragment output always has alpha one). */
    CHECK(rg64_begin(r,bg));
    rg64_state blended=writer;blended.blend=1;
    receiver_plane(v,200000,128,transparent);CHECK(rg64_submit_material(r,&blended,&shade,v,3));
    receiver_plane(v,200192,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,enhanced?red:blue));
    rc=0;
done:
    rg64_destroy(r);return rc==0;
}
/* Independent DEC boundary vectors from packed Z / known normalized DZ.
 * Flat test pixels avoid ambiguous primitive coverage; derivative values
 * are chosen away from precision thresholds. */
static int strict_decal_semantics(void){
    char error[512];rg64 *r=rg64_create(4,4,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 0;}
    int rc=1;
    const uint8_t blue[4]={0,0,255,255},red[4]={255,0,0,255};
    const float bg[4]={0,0,1,1};
    const rg64_state writer={.depth_test=1,.depth_write=1},decal={.depth_test=1};
    const rg64_material shade={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u};
    rg64_vertex v[3];
    CHECK(rg64_enable_sampled_depth(r));
    uint32_t color=rg64_color_create(r,4,4),z=rg64_depth_create(r,4,4);
    CHECK(color&&z&&rg64_bind_target(r,color,z)&&rg64_begin(r,bg));
    /* Gradient ~180 -> normalized DZ=256. Z=240000 is exactly packed
     * at step 8 (exponent 3, no near-Z multiplier). RDP DEC tolerance
     * is 2048, not the legacy cap of 1023. */
    receiver_plane(v,240000,180,blue);CHECK(rg64_submit_material(r,&writer,&shade,v,3));
    const unsigned incoming[]={237952,237951,242048,242049};
    const int pass[]={1,0,1,0};
    for(unsigned i=0;i<4;i++){
        CHECK(rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
        receiver_plane(v,incoming[i],0,red);
        CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
        CHECK(pixel(r,4,4,1,1,pass[i]?red:blue));
    }
    /* Exponent zero uses minimum receiver DZ=16, hence 128 tolerance. */
    CHECK(rg64_begin(r,bg));
    receiver_plane(v,4096,0,blue);CHECK(rg64_submit_material(r,&writer,&shade,v,3));
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
    receiver_plane(v,4224,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,red));
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,bg,1.f));
    receiver_plane(v,4225,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue));
    /* CPU-imported Z has no receiver metadata; preserve bounded fallback.
     * Far clear must reject decals irrespective of the incoming slope. */
    CHECK(rg64_clear(r,RG64_CLEAR_DEPTH,NULL,200000.f/262143.f));
    receiver_plane(v,202000,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue));
    CHECK(rg64_begin(r,bg));
    receiver_plane(v,262143,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3));
    CHECK(pixel(r,4,4,1,1,blue));
    puts("Known receiver DEC integer boundaries, near precision and unknown fallback passed");rc=0;
done:rg64_destroy(r);return rc==0;
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--strict-dz"))return strict_decal_semantics()?0:1;
    if(argc>=2&&(!strcmp(argv[1],"--receiver-dz")||!strcmp(argv[1],"--legacy-dz"))){
        if(argc==3){dump=fopen(argv[2],"wb");if(!dump)return 1;}
        int ok=resident_decal_lifetime()&&receiver_dz_semantics(!strcmp(argv[1],"--receiver-dz"));
        if(dump&&fclose(dump))ok=0;
        return ok?0:1;
    }
    char err[1024];
    rg64 *r=rg64_create(4,4,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);return 1;}
    int rc=1;
    uint32_t a=rg64_color_create(r,4,4),b=rg64_color_create(r,4,4),
             c=rg64_color_create(r,8,8),d=rg64_depth_create(r,4,4);
    const uint8_t red[4]={255,0,0,255},blue[4]={0,0,255,255},black[4]={0,0,0,0},
                  white[4]={255,255,255,255};
    const float clear[4]={0,0,0,0};
    rg64_vertex v[3];
    rg64_state state={.depth_test=1,.depth_write=1};
    rg64_stats stats;
    CHECK(a&&b&&c&&d);
    CHECK(!rg64_bind_target(r,c,d));
    CHECK(rg64_bind_target(r,a,d));
    CHECK(rg64_begin(r,clear));
    triangle(v,-0.5f,red);
    CHECK(rg64_submit(r,&state,v,3));CHECK(rg64_submit(r,&state,v,3));
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls==0);
    /* Bind must flush before switching targets. Depth is shared. */
    CHECK(rg64_bind_target(r,b,d));
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls==1&&stats.triangles==2&&stats.batch_flushes==1);
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,clear,1.f));
    triangle(v,0.5f,blue);
    CHECK(rg64_submit(r,&state,v,3));
    CHECK(pixel(r,4,4,2,2,black));
    /* GPU copy, no CPU readback used in copy. */
    CHECK(rg64_copy_color(r,b,a));CHECK(pixel(r,4,4,2,2,red));
    CHECK(rg64_copy_color(r,c,a));
    CHECK(rg64_bind_target(r,c,0));
    CHECK(pixel(r,8,8,5,5,red));
    CHECK(!rg64_submit(r,&state,v,3)); /* missing depth */
    CHECK(rg64_begin(r,clear));
    state=(rg64_state){.texture=c};
    CHECK(!rg64_submit(r,&state,v,3)); /* texture feedback */
    CHECK(!rg64_color_delete(r,c)); /* live target */
    state.texture=a;triangle(v,0,white);
    CHECK(rg64_scissor(r,0,0,4,4));
    CHECK(rg64_submit(r,&state,v,3));
    CHECK(pixel(r,8,8,2,6,red));CHECK(pixel(r,8,8,2,1,black));
    CHECK(rg64_bind_target(r,0,0));
    CHECK(rg64_color_delete(r,a)&&rg64_color_delete(r,b)&&rg64_color_delete(r,c)&&rg64_depth_delete(r,d));
    CHECK(rg64_get_stats(r,&stats)&&stats.color_copies==2&&stats.flush_boundary>=3);
    rc=0;puts("shared depth, ordered batching, resident blits, scissor and feedback guards passed");
done:
    rg64_destroy(r);
    if(!rc&&!resident_decal_lifetime())rc=1;
    if(!rc&&!borrowed_context())rc=1;
    if(!rc)puts("borrowed EGL context and GPU presentation passed");
    return rc;
}
