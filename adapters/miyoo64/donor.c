/* Compile against each pinned donor's actual headers. No replicated
 * GfxRenderingAPI layout and no per-game conditionals in the GL core. */
#include "rg64_hh_donor.h"
#include "rgds64_miyoo64_frame.h"
#include "gfx_rendering_api.h"
#include "gfx_cc.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>

enum { MAX_SHADERS=256 };
struct ShaderProgram { uint32_t id; struct CCFeatures cc; };
struct rg64_hh_donor {
    rg64_hh_frame frame;
    rg64_hh_textures *bank;
    rg64_vertex *vertices;
    uint8_t *scratch;
    size_t capacity,budget,used,*slot_bytes,scratch_capacity;
    uint32_t slots,allocated,bound[2];
    int upload_tile,linear,depth_test,depth_write,decal,alpha;
    int viewport[4],scissor[4],applied_clip[4],clip_valid;
    unsigned shader_count;
    struct ShaderProgram shaders[MAX_SHADERS],*shader;
    char error[160];
};
static _Thread_local rg64_hh_donor *active;
static void reject(rg64_hh_donor *s,const char *op){
    if(!s||s->error[0])return;
    snprintf(s->error,sizeof s->error,"%s (shader=%08x)",op,s->shader?s->shader->id:0u);
    fprintf(stderr,"[rg64-hh-unsupported] %s\n",s->error);
}
void rg64_hh_donor_unsupported(rg64_hh_donor *s,const char *op){reject(s,op?op:"unknown direct hook");}
const char *rg64_hh_donor_error(const rg64_hh_donor *s){return !s?"no session":s->error[0]?s->error:NULL;}
const rg64_frame *rg64_hh_donor_ready(const rg64_hh_donor *s){
    return s&&!s->error[0]&&s->frame.active==RG64_FRAME_READY?&s->frame:NULL;
}
static int ok(void){return active&&!active->error[0];}
rg64_hh_donor *rg64_hh_donor_open(rg64 *r,int w,int h,uint32_t slots,size_t budget,size_t capacity,int linear){
    if(active||!r||w<=0||h<=0||!slots||!budget||!capacity||
       slots>65536||capacity>SIZE_MAX/sizeof(rg64_vertex)||(linear!=0&&linear!=1))return NULL;
    rg64_hh_donor *s=calloc(1,sizeof *s);
    if(!s)return NULL;
    s->slots=slots;s->capacity=capacity;s->budget=budget;s->linear=linear;
    s->vertices=malloc(capacity*sizeof *s->vertices);
    s->slot_bytes=calloc(slots,sizeof *s->slot_bytes);
    s->bank=rg64_hh_textures_create(r,slots);
    if(!s->vertices||!s->slot_bytes||!s->bank||!rg64_hh_frame_open(&s->frame,r,w,h)){
        rg64_hh_donor_close(s);return NULL;
    }
    s->depth_test=s->depth_write=1;s->viewport[2]=s->scissor[2]=w;
    s->viewport[3]=s->scissor[3]=h;active=s;return s;
}
void rg64_hh_donor_close(rg64_hh_donor *s){
    if(!s)return;
    if(active==s)active=NULL;
    rg64_hh_frame_close(&s->frame);
    rg64_hh_textures_destroy(s->bank);
    free(s->vertices);free(s->scratch);free(s->slot_bytes);free(s);
}
static bool z01(void){return true;}
static struct ShaderProgram *lookup(uint32_t id){
    if(!active)return NULL;
    for(unsigned i=0;i<active->shader_count;i++)if(active->shaders[i].id==id)return &active->shaders[i];
    return NULL;
}
static int valid_shader(struct ShaderProgram *p){
    if(!active||!p)return 0;
    for(unsigned i=0;i<active->shader_count;i++)if(p==&active->shaders[i])return 1;
    return 0;
}
static void load(struct ShaderProgram *p){
    if(ok()&&valid_shader(p))active->shader=p;
    else reject(active,"load_shader");
}
static void unload(struct ShaderProgram *p){if(active&&(!p||p==active->shader))active->shader=NULL;}
static struct ShaderProgram *create(uint32_t id){
    if(!ok())return NULL;
    struct ShaderProgram *p=lookup(id);
    if(!p){
        if(active->shader_count==MAX_SHADERS){reject(active,"shader table capacity");return NULL;}
        p=&active->shaders[active->shader_count++];p->id=id;gfx_cc_get_features(id,&p->cc);
    }
    active->shader=p;return p;
}
static void info(struct ShaderProgram *p,uint8_t *n,bool used[2]){
    if(!n||!used||!valid_shader(p)){
        if(n)*n=0;
        if(used)used[0]=used[1]=false;
        reject(active,"shader_get_info");return;
    }
    *n=(uint8_t)p->cc.num_inputs;used[0]=p->cc.used_textures[0];used[1]=p->cc.used_textures[1];
}
static uint32_t new_texture(void){
    if(!ok())return 0;
    uint32_t id=rg64_hh_texture_slot(active->bank);
    if(!id)reject(active,"texture slot capacity");else active->allocated=id;
    return id;
}
static void select_texture(int tile,uint32_t id){
    if(!ok())return;
    if(tile<0||tile>1||id>active->allocated){reject(active,"select_texture");return;}
    active->bound[tile]=id;active->upload_tile=tile;
}
static void upload(const uint8_t *p,int w,int h,unsigned type){
    if(!ok())return;
    uint32_t id=active->bound[active->upload_tile];
    if(!id||!p||w<=0||h<=0||(size_t)w>SIZE_MAX/4u/(size_t)h||
       (type!=RG64_HH_PSM_5551&&type!=RG64_HH_PSM_8888)){reject(active,"upload_texture arguments/format");return;}
    size_t bytes=(size_t)w*h*4u,old=active->slot_bytes[id-1];
    if(bytes>active->budget-(active->used-old)){reject(active,"texture memory budget");return;}
    size_t len=type==RG64_HH_PSM_5551?bytes/2:bytes;
    /* Only 5551 conversion needs a scratch buffer. Grow on texture import,
     * not on draws; keep the largest reusable allocation within budget. */
    if(type==RG64_HH_PSM_5551&&bytes>active->scratch_capacity){
        uint8_t *next=realloc(active->scratch,bytes);
        if(!next){reject(active,"texture conversion allocation");return;}
        active->scratch=next;active->scratch_capacity=bytes;
    }
    if(!rg64_hh_texture_store(active->bank,id,type,p,len,w,h,active->scratch,active->scratch_capacity)){
        reject(active,"upload_texture storage");return;
    }
    active->slot_bytes[id-1]=bytes;active->used=active->used-old+bytes;
}
static void sampler(int tile,bool linear,uint32_t cms,uint32_t cmt){
    (void)linear; /* audited handheld donor ignores this per-call flag */
    if(!ok())return;
    if(tile<0||tile>1||cms>3||cmt>3||!active->bound[tile]||
       !rg64_hh_texture_sampling(active->bank,active->bound[tile],active->linear,
           (cms&2)?RG64_WRAP_CLAMP:RG64_WRAP_REPEAT,(cmt&2)?RG64_WRAP_CLAMP:RG64_WRAP_REPEAT))
        reject(active,"set_sampler_parameters");
}
static void depth_test(bool v){if(ok())active->depth_test=v;}
static void depth_mask(bool v){if(ok())active->depth_write=v;}
static void decal(bool v){if(ok())active->decal=v;}
static void alpha(bool v){if(ok())active->alpha=v;}
static void viewport(int x,int y,int w,int h){
    if(!ok())return;
    if(w<=0||h<=0){reject(active,"viewport dimensions");return;}
    memcpy(active->viewport,(int[4]){x,y,w,h},sizeof active->viewport);
}
static void scissor(int x,int y,int w,int h){
    if(!ok())return;
    if(w<0||h<0){reject(active,"scissor dimensions");return;}
    memcpy(active->scissor,(int[4]){x,y,w,h},sizeof active->scissor);
}
static int clip(void){
    int a[4],b[4],w=active->frame.width,h=active->frame.height;
    if(!rg64_frame_clip_scissor(w,h,active->viewport[0],active->viewport[1],active->viewport[2],active->viewport[3],a)||
       !rg64_frame_clip_scissor(w,h,active->scissor[0],active->scissor[1],active->scissor[2],active->scissor[3],b))return 0;
    int x=a[0]>b[0]?a[0]:b[0],y=a[1]>b[1]?a[1]:b[1];
    int right=a[0]+a[2]<b[0]+b[2]?a[0]+a[2]:b[0]+b[2];
    int bottom=a[1]+a[3]<b[1]+b[3]?a[1]+a[3]:b[1]+b[3];
    int box[4]={x,y,right>x?right-x:0,bottom>y?bottom-y:0};
    if(active->clip_valid&&!memcmp(active->applied_clip,box,sizeof box))return 1;
    if(!rg64_hh_frame_scissor(&active->frame,box[0],box[1],box[2],box[3]))return 0;
    memcpy(active->applied_clip,box,sizeof box);active->clip_valid=1;return 1;
}
/* Deliberately limited handheld subset, not the PC float shader translator.
 * The donor has already evaluated vertex colors. Support direct shade,
 * texture and simple modulation only; special per-pixel hooks stay out. */
static int term(unsigned x){return x==SHADER_INPUT_1?4:x==SHADER_TEXEL0?1:-1;}
static int equation(const uint8_t c[4],unsigned *a,unsigned *k,unsigned *d){
    if(c[0]==0&&c[1]==0&&c[2]==0){
        int v=term(c[3]);if(v<0)return 0;*a=15;*k=31;*d=(unsigned)v;return 1;
    }
    if(c[1]==0&&c[3]==0&&
       ((c[0]==SHADER_TEXEL0&&c[2]==SHADER_INPUT_1)||(c[2]==SHADER_TEXEL0&&c[0]==SHADER_INPUT_1))){
        *a=(unsigned)term(c[0]);*k=(unsigned)term(c[2]);*d=7;return 1;
    }
    return 0;
}
static void draw(float *buf,size_t bytes,size_t tris){
    if(!ok())return;
    if(active->frame.active!=RG64_FRAME_DRAWING||!active->shader||
       tris>SIZE_MAX/(3u*RG64_HH_VERTEX_BYTES)||bytes!=tris*3u*RG64_HH_VERTEX_BYTES||
       tris>active->capacity/3u){reject(active,"draw_triangles byte ABI/capacity");return;}
    if(!tris)return;
    struct CCFeatures *cc=&active->shader->cc;
    if(active->decal||cc->opt_fog||cc->opt_noise||cc->opt_texture_edge||cc->used_textures[1]||
       cc->num_inputs>1||(active->shader->id&0xf0000000u)){
        reject(active,"draw_triangles unsupported decal/fog/noise/edge/mux");return;
    }
    unsigned ra,rk,rd,aa=7,ak=7,ad=6;
    if(!equation(cc->c[0],&ra,&rk,&rd)){reject(active,"RGB handheld combiner");return;}
    if(active->alpha){
        if(!equation(cc->c[1],&aa,&ak,&ad)){reject(active,"alpha handheld combiner");return;}
        aa=aa==15?7:aa;ak=ak==31?7:ak;
    }
    rg64_state state={.depth_test=active->depth_test,.depth_write=active->depth_write,.blend=active->alpha};
    if(cc->used_textures[0]){
        state.texture=rg64_hh_texture_resolve(active->bank,active->bound[0]);
        if(!state.texture){reject(active,"missing texture");return;}
    }
    rg64_material m={.cycles=1,.combine_w0=(ra<<5)|rk,
        .combine_w1=(15u<<24)|(aa<<21)|(ak<<18)|(rd<<6)|(7u<<3)|ad,
        .alpha_compare=active->alpha?1:0,.alpha_threshold=8,
        .opaque_after_alpha_test=!active->alpha};
    if(!clip()||!rg64_hh_frame_draw(&active->frame,&state,&m,buf,bytes,tris,active->vertices,active->capacity))
        reject(active,"draw_triangles renderer/vertex validation");
}
static void init(void){/* EGL and resources are owned by the platform/session. */}
static void resize(void){if(ok())reject(active,"on_resize requires a new session");}
static void start(void){
    const float black[4]={0,0,0,1};
    if(ok()){
        active->clip_valid=0;
        if(!rg64_hh_frame_begin(&active->frame,black))reject(active,"start_frame");
    }
}
static void end(void){if(ok()&&!rg64_hh_frame_end(&active->frame))reject(active,"end_frame");}
static void finish(void){if(ok()&&active->frame.active!=RG64_FRAME_READY)reject(active,"finish_render before end_frame");}
static struct GfxRenderingAPI api={
    .z_is_from_0_to_1=z01,.unload_shader=unload,.load_shader=load,
    .create_and_load_new_shader=create,.lookup_shader=lookup,.shader_get_info=info,
    .new_texture=new_texture,.select_texture=select_texture,.upload_texture=upload,
    .set_sampler_parameters=sampler,.set_depth_test=depth_test,.set_depth_mask=depth_mask,
    .set_zmode_decal=decal,.set_viewport=viewport,.set_scissor=scissor,.set_use_alpha=alpha,
    .draw_triangles=draw,.init=init,.on_resize=resize,.start_frame=start,.end_frame=end,.finish_render=finish
};
struct GfxRenderingAPI *rg64_hh_donor_api(rg64_hh_donor *s){return s&&s==active?&api:NULL;}
