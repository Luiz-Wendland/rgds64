#define _POSIX_C_SOURCE 200809L
#include "oot_gpu_hooks.h"
#include "rgds_tex_index.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

double oot_gpu_now_ms(void){
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)!=0)return 0;
    return ts.tv_sec*1000.0+ts.tv_nsec/1000000.0;
}

/* Initial native-resolution replay, not a full RDP emulator. The interpreter
 * keeps its original TMEM and CPU geometry. Only the pixel path is replaced. */
enum { W=320,H=240,PW=64,PH=112,MAX_IMAGES=16,MAX_TEX=128,MAX_BG=4,PROBE_LIMIT=512,STATE_LIMIT=256, FOG_LIMIT=32 };
typedef struct {
    uint32_t geom,omH,omL,comb0,comb1;
    unsigned kind,depth_test,depth_write,blend,count;
} ModeCount;
/* Bounded live fog audit. No address, guest data, pixel read or GL wait. */
typedef struct {
    uint32_t other_l;
    unsigned cycles,geom_fog,fog_applied,blend,opaque,affine;
    unsigned alpha_min,alpha_max,zero_range;
    int mul_min,mul_max,off_min,off_max;
    uint8_t color_min[4],color_max[4];
    uint64_t triangles,first_task,last_task;
} FogCount;
typedef struct { uintptr_t addr; uint32_t id; int initialized,dirty; uint64_t generation,export_epoch,export_generation,ready_generation,ready_task; } Img;
typedef struct { uint64_t key,age; int w,h; uint32_t id; } Tex;
/* Backgrounds are much larger than TMEM textures. Keep a small independent
 * cache with exact source-byte equality, including the effective TLUT. */
typedef struct {
    uint64_t age;
    uint32_t id;
    unsigned w,h,fmt,siz,pal;
    size_t bytes;
    uint8_t *raw;
    uint8_t tlut[512];
} BgTex;
/* Storage belongs to one renderer context. Logical N64 address mappings
 * belong to a task; storage slots have no persistent address identity. */
typedef struct {
    Tex tex[MAX_TEX];
    RgdsTexIndex index;
    uint64_t age,lookups,steps,misses;
    uint32_t color[MAX_IMAGES],depth[MAX_IMAGES],scratch,bg_scratch;
    BgTex bg[MAX_BG];
} AdapterResources;
_Static_assert((int)MAX_TEX==(int)RGDS_TEX_SLOTS,"texture index capacity");
static AdapterResources resources,fi_resources;
/* Share only content-keyed textures across isolated read-only poses. */
static AdapterResources *fi_texture_owner;
static AdapterResources *texture_resources(void){return fi_texture_owner?fi_texture_owner:&resources;}
typedef struct {
    rg64 *r;
    Img color[MAX_IMAGES],depth[MAX_IMAGES];
    unsigned nc,nd;
    uint32_t bound_c,bound_d;
    int bound_w,bound_h;
    unsigned trace_binds;int trace,legacy_raster,legacy_blender,restore_depth,opaque_blender;
    uint64_t opaque_blend_draws;
    int selector_blender,color_quantize,export_direct,memory_blend,export_metrics;
    uint64_t memory_blend_draws;
    int rdp_raster,depth_tmem;
    uint64_t tmem_depth_exports,tmem_depth_far_exports,tmem_depth_hits;
    uint64_t rdp_triangles,rdp_fallback;
    uint64_t quantized_draws,dithered_draws;
    uint64_t selector_supported,selector_unsupported;
    uint64_t depth_imports,depth_import_skipped;
    uint32_t captured_depth_addr;
    int captured_depth_keep;
    struct {uint32_t color_addr,depth_addr,color,depth,scratch;int phase,color_clear,depth_clear,valid;uint64_t draws,exports;} preview;
    int sc[4],failed,live,fi_pass,fi_read_only,approx_blend,approx_depth,approx_fog,approx_alpha;
    uint64_t triangles,rectangles,uploads,bg_draws,bg_uploads,bg_hits,bg_resident,generation;
    uint64_t depth_cache_hits,depth_far_hits,resident_copies,live_epoch;
    uint64_t depth_duplicate_hits,depth_tile_hits,depth_probe_calls,depth_probe_samples;
    int depth_tile_cache,depth_region_cache,depth_verify,fog_trace,texture_reuse,texture_mask_enabled;
    unsigned depth_region_min;
    uint64_t depth_region_sparse;
    int texture_index,material_runs,vertex_memo,command_blocks,projected_memo;
    int replay_managed,replay_group;
    uint64_t depth_region_reads,depth_region_hits,depth_region_samples,depth_verify_calls,depth_probe_ns;
    unsigned depth_region_next;
    struct {uint32_t address;unsigned tx,ty;uint64_t generation;uint16_t words[256];} depth_regions[16];
    uint32_t mask_w0,mask_w1,mask_cycles;
    unsigned texture_mask;
    uint64_t texture_slots_skipped;
    uint64_t texture_reuses,texture_creations,texture_upload_bytes;
    uint64_t tmem_color_exports,tmem_export_hits,tmem_depth_rejects;
    uint64_t color_exports,color_export_ns,color_export_bytes,color_export_direct,color_export_timed;
    unsigned fog_count;
    uint64_t fog_overflow;
    FogCount fog_modes[FOG_LIMIT];
    /* 20x15 16px tiles. A bit is set only if all samples are known far. */
    uint32_t far_mask[MAX_IMAGES][15];
    /* At most 300 tiles per target. Only tiles sampled by the CPU become
     * valid; a writer clears affected row bits without scanning cache slots. */
    uint32_t depth_tile_valid[MAX_IMAGES][15];
    uint64_t depth_tile_generation[MAX_IMAGES][15][20];
    uint32_t copy_source;
    int copy_pending;
    struct {uint32_t address;int x,y;uint32_t word;uint64_t generation;} depth_cache[64];
    int probe_x,probe_y,probe_truncated,probe_error;
    unsigned probe_events;
    uint32_t output_addr;
    int profile,inspect,experiment;
    unsigned experiment_changes,mode_count,mode_overflow;
    uint64_t texture_hits,texture_evictions,texture_resolves;
    double resolve_ms;
    ModeCount modes[STATE_LIMIT];
} AdapterState;
static AdapterState a,fi_saved;
/* Native owner knows whether there is another pose to reuse the tape.
 * Direct adapter fixtures retain explicit task-epoch control. */
void oot_gpu_replay_scope(int managed,int active){
    a.replay_managed=!!managed;a.replay_group=!!active;
}
static int replay_reuse_allowed(void){return !a.replay_managed||a.replay_group;}
uint64_t oot_gpu_command_block_epoch(void){
    return replay_reuse_allowed()&&a.live&&a.command_blocks&&!a.failed&&!a.profile&&!a.inspect&&a.probe_x<0&&!a.preview.phase&&!gx_fast&&!gx_ge_scanning()?a.live_epoch:0;
}
int oot_gpu_projected_enabled(void){return a.projected_memo;}
uint64_t oot_gpu_vertex_memo_epoch(void){
    return replay_reuse_allowed()&&a.live&&(a.vertex_memo||a.projected_memo)&&!a.failed&&!a.profile&&!a.inspect&&a.probe_x<0&&!a.preview.phase&&!gx_fast&&!gx_ge_scanning()?a.live_epoch:0;
}
/* No resource ownership in this cache. A run is bounded by the donor's
 * contiguous triangle opcodes; no texture/TMEM/target writes between them. */
static struct {int active,valid;rg64_state state;rg64_material material;
    int depth,blend,fog;uint64_t opaque,selector_ok,selector_fallback,unused;
} tri_run;
static uint64_t tri_run_prepares[2],tri_run_hits[2];
void oot_gpu_tri_run_begin(void){
    tri_run.active=a.live&&a.material_runs&&!a.failed&&!a.profile&&!a.inspect&&a.probe_x<0&&
        !a.preview.phase&&!a.rdp_raster&&!a.memory_blend&&!a.color_quantize&&!gx_fast&&!gx_ge_scanning()&&
        (a.experiment==OOT_DIAG_NORMAL||a.experiment==OOT_DIAG_DECAL_RESIDENT);
    tri_run.valid=0;
}
void oot_gpu_tri_run_end(void){tri_run.active=tri_run.valid=0;}
void oot_gpu_tri_run_stats(uint64_t out[4]){
    out[0]=tri_run_prepares[0];out[1]=tri_run_hits[0];out[2]=tri_run_prepares[1];out[3]=tri_run_hits[1];
}
/* Temporary transfer storage is not renderer state. Keep separate buffers
 * so no 300 KiB scratch copy occurs on either side of every FI replay. */
static uint8_t canonical_pixels[W*H*4],fi_pixels[W*H*4];
static uint8_t *pixel_scratch(void){return a.fi_pass?fi_pixels:canonical_pixels;}
static uint32_t fi_color_pending,fi_depth_pending;
static uint64_t fi_output_direct,fi_output_copies;
void oot_gpu_fi_output_counts(uint64_t out[2]){out[0]=fi_output_direct;out[1]=fi_output_copies;}
static int fi_lazy;
static const char *fi_last_reason;
static double fi_deadline_ms;
static uint64_t fi_inert_markers,fi_hd_bg_markers;
static struct {
    uint64_t passes,color_copies,depth_copies,color_avoided,depth_avoided;
    uint64_t full_color,full_depth,texture_hits,texture_misses,texture_upload_bytes;
} fi_metrics;
enum { FI_REASON_CAP=32 };
static struct { const char *name; uint64_t count; unsigned cmd; } fi_reasons[FI_REASON_CAP];
static unsigned fi_reason_count;
static uint64_t fi_reason_overflow;
static void fi_reason(const char *why){
    if(fi_last_reason)return;
    fi_last_reason=why;
    for(unsigned i=0;i<fi_reason_count;i++)if(!strcmp(fi_reasons[i].name,why)){
        fi_reasons[i].count++;return;
    }
    if(fi_reason_count==FI_REASON_CAP){fi_reason_overflow++;return;}
    fi_reasons[fi_reason_count].name=why;
    fi_reasons[fi_reason_count].count=1;
    fi_reasons[fi_reason_count++].cmd=(unsigned)gx.curCmd;
}
const char *oot_gpu_fi_last_reason(void){return fi_last_reason?fi_last_reason:"none";}
void oot_gpu_fi_copy_counts(uint64_t out[4]){
    out[0]=fi_metrics.color_copies;out[1]=fi_metrics.depth_copies;
    out[2]=fi_metrics.color_avoided;out[3]=fi_metrics.depth_avoided;
}

static int fail(const char *why){
    if(!a.failed&&a.fi_read_only)fi_reason(why);
    if(!a.failed&&!a.fi_read_only){
        fprintf(stderr,"oot-gpu: %s (cmd=%08x task=%llu)\n",why,gx.curCmd,(unsigned long long)a.live_epoch);
        fprintf(stderr,"[zc-target] width=%u height=%u stride=%u fmt=%u siz=%u hr=%d alias=%d cycle=%u fill=%08x scissor=%u,%u,%u,%u preview_phase=%d\n",
            (unsigned)gx.cimgRawW,(unsigned)(a.preview.phase==2?PH:gx.cimgRawW==W?H:0),
            (unsigned)(((uint64_t)gx.cimgRawW*(4u<<(gx.cimg.siz&3))+7u)/8u),
            (unsigned)gx.cimg.fmt,(unsigned)gx.cimg.siz,gx.hrActive,
            gx.cimgRaw&&gx.cimgRaw==gx.zimgRaw,(unsigned)((gx.omH>>GX_CYC_SHIFT)&3u),
            (unsigned)gx.fillColor,(unsigned)gx.scissorX0,(unsigned)gx.scissorY0,
            (unsigned)gx.scissorX1,(unsigned)gx.scissorY1,a.preview.phase);
    }
    a.failed=1;return 0;
}
void oot_gpu_fi_set_deadline(double deadline_ms){fi_deadline_ms=deadline_ms;}
int oot_gpu_fi_abort_requested(void){
    if(!a.fi_read_only)return 0;
    if(a.failed)return 1;
    if(fi_deadline_ms>0&&oot_gpu_now_ms()>=fi_deadline_ms){fail("pose_deadline");return 1;}
    return 0;
}
static int valid_range(uintptr_t addr,size_t bytes){
    return addr>=0x80000000u&&addr<gx_ram_end&&bytes<=(size_t)(gx_ram_end-addr);
}
static int overlaps(uintptr_t x,uintptr_t y){
    return x<=y?y-x<W*H*2u:x-y<W*H*2u;
}
static void rgba16(uint16_t c,uint8_t p[4]){
    unsigned r=(c>>11)&31,g=(c>>6)&31,b=(c>>1)&31;
    p[0]=(uint8_t)((r<<3)|(r>>2));p[1]=(uint8_t)((g<<3)|(g>>2));
    p[2]=(uint8_t)((b<<3)|(b>>2));p[3]=(c&1)?255:0;
}
static uint16_t be16(const uint8_t *p){return (uint16_t)((p[0]<<8)|p[1]);}
/* Materialize at first actual use; never resurrect a target invalidated
 * by a cross-kind alias in this pose. Canonical images are read-only. */
static int fi_materialize(Img *im,int depth){
    if(!fi_lazy)return 1;
    unsigned i=(unsigned)(im-(depth?a.depth:a.color));
    uint32_t *pending=depth?&fi_depth_pending:&fi_color_pending;
    uint32_t bit=1u<<i;
    if(!(*pending&bit))return 1;
    *pending&=~bit;
    if(!im->initialized){
        if(depth)fi_metrics.depth_avoided++;else fi_metrics.color_avoided++;
        return 1;
    }
    uint32_t src=depth?fi_saved.depth[i].id:fi_saved.color[i].id;
    int ok=depth?rg64_copy_depth(a.r,im->id,src):rg64_copy_color(a.r,im->id,src);
    if(!ok)return fail(depth?"FI depth snapshot":"FI color snapshot");
    if(depth)fi_metrics.depth_copies++;else fi_metrics.color_copies++;
    return 1;
}
static void fi_discard_clear(uintptr_t addr,int depth,const int b[4]){
    if(!fi_lazy||b[0]>0||b[1]>0||b[2]<W||b[3]<H||
       gx.scissorX0||gx.scissorY0||gx.scissorX1<W||gx.scissorY1<H)return;
    Img *list=depth?a.depth:a.color;
    unsigned count=depth?a.nd:a.nc;
    uint32_t *pending=depth?&fi_depth_pending:&fi_color_pending;
    for(unsigned i=0;i<count;i++)if(list[i].addr==addr&&list[i].initialized&&(*pending&(1u<<i))){
        *pending&=~(1u<<i);
        if(depth){fi_metrics.depth_avoided++;fi_metrics.full_depth++;}
        else {fi_metrics.color_avoided++;fi_metrics.full_color++;}
        return;
    }
}
static int load_color(Img *im){
    if(!fi_materialize(im,0))return 0;
    if(im->initialized)return 1;
    const uint8_t *src=(const uint8_t *)im->addr;
    for(int y=0;y<H;++y)for(int x=0;x<W;++x)
        rgba16(be16(src+2*(y*W+x)),pixel_scratch()+4*((H-1-y)*W+x));
    if(!rg64_color_upload(a.r,im->id,pixel_scratch(),sizeof canonical_pixels))return fail("initial color upload");
    im->initialized=1;im->dirty=0;im->generation=++a.generation;return 1;
}
static Img *image_ex(uintptr_t addr,int depth,int initialize){
    Img *list=depth?a.depth:a.color;
    unsigned *n=depth?&a.nd:&a.nc;
    if(!valid_range(addr,W*H*2u)){fail("image outside captured RAM");return NULL;}
    for(unsigned i=0;i<*n;++i){
        if(list[i].addr==addr)return depth||!initialize||load_color(&list[i])?&list[i]:NULL;
        if(overlaps(list[i].addr,addr)){fail("overlapping image aliases are not implemented");return NULL;}
    }
    /* Exact cross-kind alias is allowed for the N64 depth-clear command, not
       for ordinary color draws. Partial overlaps are always unsupported. */
    Img *other=depth?a.color:a.depth;unsigned count=depth?a.nc:a.nd;
    for(unsigned i=0;i<count;++i)if(overlaps(other[i].addr,addr)){
        /* Only live, exact-address role changes are supported. The active
           color and depth attachments may NEVER alias in a draw. */
        if(a.live&&other[i].addr==addr)continue;
        fail("color/depth alias outside explicit depth clear");return NULL;
    }
    if(*n==MAX_IMAGES){fail("image registry exhausted");return NULL;}
    uint32_t *pool=depth?resources.depth:resources.color;
    uint32_t id=pool[*n];
    if(!id){
        id=depth?rg64_depth_create(a.r,W,H):rg64_color_create(a.r,W,H);
        if(!id){fail("GPU image allocation");return NULL;}
        pool[*n]=id;
    }
    Img *im=&list[(*n)++];*im=(Img){.addr=addr,.id=id};
    if(!depth&&initialize&&!load_color(im))return NULL;
    return im;
}
static Img *image(uintptr_t addr,int depth){return image_ex(addr,depth,1);}
static int clampi(int v,int max){return v<0?0:v>max?max:v;}
static int bind(uint32_t color,uint32_t depth){
    if(a.bound_c!=color||a.bound_d!=depth){
        if(!rg64_bind_target(a.r,color,depth))return fail("bind target");
        a.bound_c=color;a.bound_d=depth;
        a.bound_w=(color&&(color==a.preview.color||color==a.preview.scratch))?PW:W;
        a.bound_h=(color&&(color==a.preview.color||color==a.preview.scratch))?PH:H;
        a.sc[0]=-1;
        if(a.live&&a.trace&&a.trace_binds<2048){
            fprintf(stderr,"[zc-bind] ms=%.3f task=%llu color_id=%u depth_id=%u size=%dx%d\n",
                oot_gpu_now_ms(),(unsigned long long)a.live_epoch,color,depth,a.bound_w,a.bound_h);
            a.trace_binds++;
        }
    }
    return 1;
}
static int scissor(int x0,int y0,int x1,int y1){
    int w=a.bound_w?a.bound_w:W,h=a.bound_h?a.bound_h:H;
    int s[4]={clampi(x0,w),clampi(y0,h),clampi(x1,w),clampi(y1,h)};
    if(s[2]<s[0])s[2]=s[0];
    if(s[3]<s[1])s[3]=s[1];
    if(memcmp(a.sc,s,sizeof s)){
        if(!rg64_scissor(a.r,s[0],s[1],s[2]-s[0],s[3]-s[1]))return fail("scissor");
        memcpy(a.sc,s,sizeof s);
    }
    return 1;
}
static int current_scissor(void){
    return scissor(gx.scissorX0,gx.scissorY0,gx.scissorX1,gx.scissorY1);
}
static int clear_depth(Img *d,float z,int x0,int y0,int x1,int y1){
    if(!resources.scratch)resources.scratch=rg64_color_create(a.r,W,H);
    if(!resources.scratch||!bind(resources.scratch,d->id)||!scissor(x0,y0,x1,y1)||
       !rg64_clear(a.r,RG64_CLEAR_DEPTH,NULL,z))return fail("depth clear");
    return 1;
}
/* Do not import potentially stale RAM after a GPU-owned color/depth role
 * change. The ownership/invalidation contract is still required; this
 * experiment does not emulate arbitrary overlapping framebuffer aliases. */
static int depth_ram_available(const Img *d){
    for(unsigned i=0;i<a.nc;i++)
        if(a.color[i].initialized&&a.color[i].dirty&&
           overlaps(a.color[i].addr,d->addr))return 0;
    return 1;
}
static int init_depth(Img *d){
    if(!fi_materialize(d,1))return 0;
    if(d->initialized)return 1;
    const uint8_t *p=(const uint8_t *)d->addr;
    int all_far=1;
    for(unsigned i=0;i<W*H;++i)if((be16(p+i*2)>>2)!=0x3fff){
        all_far=0;break;
    }
    int imported=0;
    /* Replay opts in only for the fully captured initial Z target. Live
     * import still follows its existing ownership/exclusion rules. */
    const int replay_import=!a.live&&a.captured_depth_keep&&
        d->addr==a.captured_depth_addr;
    if(!all_far&&!a.fi_pass&&((a.restore_depth&&a.live)||replay_import)){
        if(depth_ram_available(d)){
            uint32_t *z=malloc((size_t)W*H*sizeof(*z));
            if(!z)return fail("depth import allocation");
            for(int y=0;y<H;y++)for(int x=0;x<W;x++){
                /* Same compressed Z14 -> Z18 decode as the software donor.
                 * Replicate 18 bits to UNORM32 and flip rows for GLES.
                 * Hidden DZ bits and compressed-depth compare are separate. */
                uint32_t v=gx_zdecomp(be16(p+2*(y*W+x))>>2);
                z[(H-1-y)*W+x]=(v<<14)|(v>>4);
            }
            int ok=rg64_depth_upload(a.r,d->id,z,(size_t)W*H);
            free(z);
            if(!ok)return fail("initial depth upload");
            imported=1;a.depth_imports++;
        }else a.depth_import_skipped++;
    }
    if(!imported){
        if(!all_far)a.approx_depth++;
        if(!clear_depth(d,1.f,0,0,W,H))return 0;
    }
    d->initialized=1;d->generation=++a.generation;
    /* Imported nonuniform depth cannot inherit a known-far mask or cached
     * generation from a prior GPU image. Probe actual samples as needed. */
    if(a.live)for(unsigned y=0;y<15;y++){
        a.far_mask[d-a.depth][y]=imported?0:0xfffffu;
        a.depth_tile_valid[d-a.depth][y]=0;
    }
    return 1;
}
static int target(int use_depth){
    if(a.failed)return 0;
    if(a.preview.phase==2){
        if(gx.hrActive||gx.cimgRawW!=PW||gx.cimg.fmt!=0||gx.cimg.siz!=2||
           (uintptr_t)gx.cimgRaw!=a.preview.color_addr||
           (use_depth&&((uintptr_t)gx.zimgRaw!=a.preview.depth_addr||!a.preview.depth_clear))||
           !a.preview.color_clear)return fail("unsupported preview draw target");
        return bind(a.preview.color,use_depth?a.preview.depth:0)&&current_scissor();
    }
    if(gx.hrActive||gx.cimgRawW!=W||gx.cimg.siz!=2||gx.cimg.fmt!=0||
       !gx.cimgRaw||((!a.live||use_depth)&&gx.cimgRaw==gx.zimgRaw))
        return fail("unsupported color target (need RGBA16 320x240)");
    Img *c=image((uintptr_t)gx.cimgRaw,0);
    Img *d=NULL;
    if(use_depth){
        if(!gx.zimgRaw)return fail("missing depth target");
        d=image((uintptr_t)gx.zimgRaw,1);
        if(!d||!init_depth(d))return 0;
    }
    return c&&bind(c->id,d?d->id:0)&&current_scissor();
}
static void color_written(Img *c){
    if(!a.live)return;
    c->initialized=1;c->dirty=1;c->generation=++a.generation;
    for(unsigned i=0;i<a.nd;i++)if(a.depth[i].addr==c->addr){
        a.depth[i].initialized=0;a.depth[i].generation=++a.generation;
        memset(a.depth_tile_valid[i],0,sizeof a.depth_tile_valid[i]);
        memset(a.far_mask[i],0,sizeof a.far_mask[i]);
    }
}
static void mark_color_write(void){
    if(a.preview.phase==2&&a.bound_c==a.preview.color){a.preview.draws++;return;}
    if(a.live)for(unsigned i=0;i<a.nc;++i)if(a.color[i].id==a.bound_c)color_written(&a.color[i]);
}
static int mark_depth_write(void){
    if(a.live)for(unsigned i=0;i<a.nd;++i)if(a.depth[i].id==a.bound_d){
        Img *d=&a.depth[i];d->generation=++a.generation;
        for(unsigned j=0;j<a.nc;j++)if(a.color[j].addr==d->addr){
            a.color[j].initialized=0;a.color[j].dirty=0;a.color[j].ready_generation=0;
            a.color[j].generation=++a.generation;
        }
        return (int)i;
    }
    return -1;
}
/* Invalidate every tile potentially touched by a depth-writing primitive.
   Only fully cleared tiles regain known-far status. Never infer depth from
   a guessed triangle coverage or return stale cache after a draw. */
static void depth_tiles(int index,int x0,int y0,int x1,int y1,int far_clear){
    if(index<0)return;
    x0=clampi(x0,W);x1=clampi(x1,W);y0=clampi(y0,H);y1=clampi(y1,H);
    if(x0>=x1||y0>=y1)return;
    unsigned first=(unsigned)x0/16,last=((unsigned)x1-1)/16;
    uint32_t affected=((2u<<last)-1u)&~((1u<<first)-1u);
    if(a.depth_tile_cache)
        for(unsigned y=(unsigned)y0/16;y<=((unsigned)y1-1)/16;y++)
            a.depth_tile_valid[index][y]&=~affected;
    if(!far_clear){
        for(unsigned y=(unsigned)y0/16;y<=((unsigned)y1-1)/16;y++)a.far_mask[index][y]&=~affected;
        return;
    }
    /* A partial far clear cannot make a mixed tile uniform. Already-far
       tiles remain far, while fully covered tiles become far. */
    unsigned left=((unsigned)x0+15)/16,right=(unsigned)x1/16;
    uint32_t full=right>left?((1u<<right)-1u)&~((1u<<left)-1u):0;
    for(unsigned y=((unsigned)y0+15)/16;y<(unsigned)y1/16;y++)a.far_mask[index][y]|=full;
}
static void depth_triangle(const GxVtx *p,const GxVtx *q,const GxVtx *r){
    int index=mark_depth_write();if(index<0)return;
    if(!isfinite(p->sx)||!isfinite(p->sy)||!isfinite(q->sx)||!isfinite(q->sy)||!isfinite(r->sx)||!isfinite(r->sy)){
        depth_tiles(index,0,0,W,H,0);return;
    }
    float x0=fminf(p->sx,fminf(q->sx,r->sx)),x1=fmaxf(p->sx,fmaxf(q->sx,r->sx));
    float y0=fminf(p->sy,fminf(q->sy,r->sy)),y1=fmaxf(p->sy,fmaxf(q->sy,r->sy));
    /* Clamp before float-to-int conversion. Extra pixel on all sides is
       conservative for edge/rounding behavior of the GPU rasterizer. */
    int l=(int)floorf(fmaxf(0.f,fminf(W,x0-1.f))),rr=(int)ceilf(fmaxf(0.f,fminf(W,x1+1.f)));
    int top=(int)floorf(fmaxf(0.f,fminf(H,y0-1.f))),bt=(int)ceilf(fmaxf(0.f,fminf(H,y1+1.f)));
    if(a.sc[0]>=0){
        if(l<a.sc[0])l=a.sc[0];if(top<a.sc[1])top=a.sc[1];
        if(rr>a.sc[2])rr=a.sc[2];if(bt>a.sc[3])bt=a.sc[3];
    }
    depth_tiles(index,l,top,rr,bt,0);
}
static uint32_t texture(const GxTex *t){
    if(!t||!t->px)return 0;
    if(t->w<=0||t->h<=0||t->w>4096||t->h>4096){fail("texture dimensions");return 0;}
    AdapterResources *cache=texture_resources();
    Tex *slot=&cache->tex[0],*hit=NULL;
    unsigned steps=0;
    cache->lookups++;
    if(a.texture_index){
        int found=rgds_tex_find(&cache->index,t->key,(unsigned)t->w,(unsigned)t->h,&steps);
        if(found>=0)hit=&cache->tex[found];
    }else for(unsigned i=0;i<MAX_TEX;i++){
        Tex *e=&cache->tex[i];steps++;
        if(e->id&&e->key==t->key&&e->w==t->w&&e->h==t->h){hit=e;break;}
    }
    cache->steps+=steps;
    if(hit){
        if(a.profile)a.texture_hits++;
        if(a.fi_read_only)fi_metrics.texture_hits++;
        hit->age=++cache->age;return hit->id;
    }
    cache->misses++;
    for(unsigned i=0;i<MAX_TEX;i++){
        Tex *e=&cache->tex[i];
        if(!e->id||(slot->id&&e->age<slot->age))slot=e;
    }
    if(a.fi_read_only)fi_metrics.texture_misses++;
    uint32_t id=0;
    /* The donor key includes decoded texture content. Retain the exact
     * existing LRU identity policy; only recycle same-sized GPU storage.
     * Upload observes the renderer's pending texture dependencies. */
    if(slot->id&&a.texture_reuse&&slot->w==t->w&&slot->h==t->h){
        id=slot->id;
        if(!rg64_texture_upload(a.r,id,t->w,t->h,t->px)){fail("texture reuse upload");return 0;}
        a.texture_reuses++;
        if(a.profile)a.texture_evictions++;
    }else{
        /* Allocate before replacing a valid victim. */
        id=rg64_texture_create(a.r,t->w,t->h,t->px);
        if(!id){fail("texture upload");return 0;}
        if(slot->id){
            if(!rg64_texture_delete(a.r,slot->id)){
                rg64_texture_delete(a.r,id);fail("texture eviction");return 0;
            }
            if(a.profile)a.texture_evictions++;
        }
        a.texture_creations++;
    }
    if(a.fi_read_only)fi_metrics.texture_upload_bytes+=(uint64_t)t->w*t->h*4u;
    a.texture_upload_bytes+=(uint64_t)t->w*t->h*4u;
    *slot=(Tex){t->key,++cache->age,t->w,t->h,id};
    rgds_tex_set(&cache->index,(unsigned)(slot-cache->tex),t->key,(unsigned)t->w,(unsigned)t->h);
    a.uploads++;
    return id;
}
static void tile(rg64_tile *out,const GxTile *t,const GxTex *tex,int filter){
    *out=(rg64_tile){.mode=filter?RG64_TILE_THREE_POINT:RG64_TILE_POINT,
        .cms=t->cms,.cmt=t->cmt,.masks=t->masks,.maskt=t->maskt,
        .shifts=t->shifts,.shiftt=t->shiftt,.uls=t->uls,.ult=t->ult,
        .clip_width=(uint16_t)(tex&&tex->clipw>0?tex->clipw:1),
        .clip_height=(uint16_t)(tex&&tex->cliph>0?tex->cliph:1)};
}
/* Opt-in local pixel diagnostic. Bounds are conservative, not proof of
 * coverage. Before/after readbacks force submission and may alter batching.
 * Unchanged color cannot distinguish rejection from same-color writes. */
typedef struct { int active; uint8_t before[4]; } Probe;
static int probe_hits(float x0,float y0,float x1,float y1){
    if(a.probe_x<0)return 0;
    float x=a.probe_x+0.5f,y=a.probe_y+0.5f;
    return x>=x0&&x<=x1&&y>=y0&&y<=y1;
}
static int probe_budget(void){
    if(a.probe_events<PROBE_LIMIT){a.probe_events++;return 1;}
    if(!a.probe_truncated){
        fprintf(stderr,"Probe: event limit reached; trace truncated\n");
        a.probe_truncated=1;
    }
    return 0;
}
static int probe_begin(Probe *p,float x0,float y0,float x1,float y1){
    p->active=0;
    if(!probe_hits(x0,y0,x1,y1)||!probe_hits(a.sc[0],a.sc[1],a.sc[2],a.sc[3])||
       a.sc[2]<=a.sc[0]||a.sc[3]<=a.sc[1]||!probe_budget())return 1;
    if(!rg64_read_pixel(a.r,a.probe_x,a.probe_y,p->before)){
        if(!a.live)return fail("probe before");
        a.probe_error=1;a.probe_x=-1;return 1;
    }
    p->active=1;return 1;
}
static int probe_end(const Probe *p,const char *kind,const rg64_state *s,float zmin,float zmax){
    if(!p->active)return 1;
    uint8_t after[4];
    if(!rg64_read_pixel(a.r,a.probe_x,a.probe_y,after)){
        if(!a.live)return fail("probe after");
        a.probe_error=1;a.probe_x=-1;return 1;
    }
    fprintf(stderr,"Probe: event=%u kind=%s xy=%d,%d cmd=%08x color=%08x depth=%08x "
        "geom=%08x omH=%08x omL=%08x comb=%08x/%08x zmode=%u "
        "gl_depth_test=%u gl_depth_write=%u gl_blend=%u zrange=%.7g,%.7g "
        "fog=%u,%u,%u,%u fog_range=%d,%d prim_alpha=%u "
        "before=%u,%u,%u,%u after=%u,%u,%u,%u changed=%d\n",
        a.probe_events,kind,a.probe_x,a.probe_y,(unsigned)gx.curCmd,
        (unsigned)(uintptr_t)gx.cimgRaw,(unsigned)(uintptr_t)gx.zimgRaw,
        (unsigned)gx.geom,(unsigned)gx.omH,(unsigned)gx.omL,
        (unsigned)gx.combW0,(unsigned)gx.combW1,(unsigned)((gx.omL&GX_RM_ZMODE_MASK)>>10),
        s?(unsigned)s->depth_test:0u,s?(unsigned)s->depth_write:0u,s?(unsigned)s->blend:0u,zmin,zmax,
        (unsigned)gx.fogc[0],(unsigned)gx.fogc[1],(unsigned)gx.fogc[2],(unsigned)gx.fogc[3],
        (int)gx.fogMul,(int)gx.fogOff,(unsigned)gx.prim[3],
        (unsigned)p->before[0],(unsigned)p->before[1],(unsigned)p->before[2],(unsigned)p->before[3],
        (unsigned)after[0],(unsigned)after[1],(unsigned)after[2],(unsigned)after[3],
        memcmp(p->before,after,4)!=0);
    return 1;
}
static void count_mode(unsigned kind,const rg64_state *s){
    if(!a.inspect)return;
    ModeCount key={.geom=gx.geom,.omH=gx.omH,.omL=gx.omL,.comb0=gx.combW0,
        .comb1=gx.combW1,.kind=kind,.depth_test=s->depth_test,.depth_write=s->depth_write,
        .blend=s->blend,.count=1};
    for(unsigned i=0;i<a.mode_count;i++){
        ModeCount *p=&a.modes[i];
        if(p->geom==key.geom&&p->omH==key.omH&&p->omL==key.omL&&
           p->comb0==key.comb0&&p->comb1==key.comb1&&p->kind==key.kind&&
           p->depth_test==key.depth_test&&p->depth_write==key.depth_write&&p->blend==key.blend){
            p->count++;return;
        }
    }
    if(a.mode_count==STATE_LIMIT){a.mode_overflow++;return;}
    a.modes[a.mode_count++]=key;
}
/* G_RM_OPA_SURF sets FORCE_BL but P=M=IN, A=0, B=1: the
 * donor returns IN without reading memory. In two-cycle mode only
 * admit an exact PASS or the already supported FOG_SHADE_A first cycle.
 * Do not infer the remaining blend equation from FORCE_BL alone. */
static int donor_opaque_blend(uint32_t l,unsigned cyc){
    if(!(l&GX_RM_FORCE_BL))return 0;
    const uint32_t mask0=(3u<<30)|(3u<<26)|(3u<<22)|(3u<<18);
    const uint32_t pass0=(3u<<26)|(2u<<18);
    const uint32_t fog0=(3u<<30)|(2u<<26);
    if(cyc==GX_CYC_1)return (l&mask0)==pass0;
    if(cyc==GX_CYC_2)return (l&(mask0>>2))==(pass0>>2)&&
        ((l&mask0)==pass0||(l&mask0)==fog0);
    return 0;
}
/* Exact selector subset of the pinned donor's blend_cycle/gx_pipe_px.
 * All accepted non-memory operations are representable as a pass or one
 * fog mix. Do not advertise arbitrary RDP blending/coverage equivalence. */
static int selector_blend(uint32_t l,unsigned cyc,rg64_state *s,rg64_material *m){
    const unsigned force=!!(l&GX_RM_FORCE_BL);
    const unsigned full_alpha=(l&GX_RM_ALPHA_CVG_SEL)&&!(l&GX_RM_CVG_X_ALPHA);
    unsigned p0=(l>>30)&3u,a0=(l>>26)&3u,m0=(l>>22)&3u,b0=(l>>18)&3u;
    unsigned p1=(l>>28)&3u,a1=(l>>24)&3u,m1=(l>>20)&3u,b1=(l>>16)&3u;
    unsigned fog=RG64_FOG_OFF,blend=0;
    if(cyc==GX_CYC_1&&!force){
        if(p0==3)fog=RG64_FOG_FULL;
        else if(p0!=0)return 0;
    }else{
        /* With P=M=IN, the donor's normalized blend is exactly IN,
         * including its zero-weight fallback. */
        if(p0==0&&m0==0){}
        else if(p0==3&&m0==0&&b0==0){
            fog=a0==0?(full_alpha?RG64_FOG_FULL:RG64_FOG_COMBINER_ALPHA):
                a0==1?RG64_FOG_COLOR_ALPHA:a0==2?RG64_FOG_SHADE_ALPHA:RG64_FOG_OFF;
        }else if(cyc==GX_CYC_1&&force&&p0==0&&a0==0&&m0==1&&b0==0)blend=1;
        else return 0;
        if(cyc==GX_CYC_2){
            if(!force){
                if(p1==3)fog=RG64_FOG_FULL;
                else if(p1!=0)return 0;
            }else if(p1==0&&m1==0){}
            else if(p1==0&&a1==0&&m1==1&&b1==0)blend=1;
            else return 0;
        }
    }
    s->blend=blend;
    m->fog_blend=(uint8_t)fog;
    if(fog)memcpy(m->fog_color,gx.fogc,4);
    /* Alpha rejection still sees the combiner result. Full alpha applies
     * only afterward, as in the donor. GL memory blending remains a
     * quantized approximation to the donor's RGBA16 destination. */
    m->opaque_after_alpha_test=!blend||full_alpha;
    return 1;
}
static int material(rg64_state *s,rg64_material *m,int kind,int copy){
    int is_rect=kind!=0;
    unsigned cyc=(gx.omH>>GX_CYC_SHIFT)&3u;
    if(!copy&&cyc>GX_CYC_2)return fail("unsupported combiner cycle");
    memset(s,0,sizeof *s);memset(m,0,sizeof *m);
    /* The donor interpolates RGBA and Z with screen-space gradients.
       Only texture S/T receives the reciprocal-W correction. */
    s->affine_shade=!a.legacy_raster&&!is_rect;
    s->depth_test=!is_rect&&(gx.geom&GX_G_ZBUFFER)&&(gx.omL&GX_RM_Z_CMP)&&gx.zimgRaw;
    s->depth_write=!is_rect&&(gx.geom&GX_G_ZBUFFER)&&(gx.omL&GX_RM_Z_UPD)&&gx.zimgRaw;
    s->blend=!copy&&!!(gx.omL&GX_RM_FORCE_BL);
    if(s->blend&&a.opaque_blender&&!a.legacy_blender&&donor_opaque_blend(gx.omL,cyc)){
        s->blend=0;m->opaque_after_alpha_test=1;a.opaque_blend_draws++;
    }
    if((gx.omL&GX_RM_ZMODE_MASK)==GX_RM_ZMODE_DEC)a.approx_depth++;
    m->combine_w0=gx.combW0;m->combine_w1=gx.combW1;m->cycles=cyc==GX_CYC_2?2:1;
    memcpy(m->primitive,gx.prim,4);memcpy(m->environment,gx.env,4);
    m->lod_fraction=GX_LODF_SEM_LOD;m->primitive_lod_fraction=gx.primLodFrac;
    m->alpha_compare=!a.legacy_blender&&(gx.omL&3)==3?3:(gx.omL&3)==1;m->alpha_threshold=gx.blendc[3];
    m->coverage_times_alpha=!!(gx.omL&GX_RM_CVG_X_ALPHA);
    /* The pinned donor's two-cycle blender consumes the final combiner
     * output. Only recognize the exact common fog + input selector pair.
     * Other framebuffer-dependent blender modes remain approximations. */
    if(!a.legacy_blender&&!copy&&cyc==GX_CYC_2&&((gx.omL>>30)&3u)==3u&&
       ((gx.omL>>26)&3u)==2u&&((gx.omL>>22)&3u)==0u&&
       ((gx.omL>>18)&3u)==0u&&((gx.omL>>28)&3u)==0u&&
       (!s->blend||(((gx.omL>>24)&3u)==0u&&((gx.omL>>20)&3u)==1u&&((gx.omL>>16)&3u)==0u))){
        m->fog_blend=1;memcpy(m->fog_color,gx.fogc,4);
    }
    int selector_exact=0;
    if(a.selector_blender&&!a.legacy_blender&&!copy){
        selector_exact=selector_blend(gx.omL,cyc,s,m);
        if(selector_exact)a.selector_supported++;
        else a.selector_unsupported++;
    }
    if(s->blend)a.approx_blend++;
    if(!is_rect&&(gx.geom&GX_G_FOG)&&!m->fog_blend)a.approx_fog++;
    if(copy){
        /* D=TEXEL0 in cycle 1. COPY uses point sampling, opaque surviving pixels
           (current preview keeps the sampled alpha rather than N64 coverage). */
        m->cycles=1;m->combine_w0=(15u<<5)|31u;
        m->combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(1u<<6)|(7u<<3)|1u;
        m->alpha_compare=(gx.omL&3)!=0;m->alpha_threshold=gx.blendc[3]?gx.blendc[3]:1;
        m->coverage_times_alpha=0;
    }
    if(!target(s->depth_test||s->depth_write))return 0;
    if(a.color_quantize||a.memory_blend){
        unsigned mode=RG64_COLOR_RGBA8;
        int memory=a.memory_blend&&selector_exact&&s->blend&&!copy&&gx.cimg.siz==2;
        /* Both setters flush old work before changing policy. Disable
         * memory mode before submitting unsupported/ordinary materials. */
        if(!rg64_set_material_memory_blend(a.r,memory))return fail("material memory blend");
        if(memory||(a.color_quantize&&selector_exact&&!s->blend&&!copy&&gx.cimg.siz==2)){
            unsigned cd=(gx.omH>>6)&3u;
            mode=RG64_COLOR_RGBA5551;
            /* Donor option 1 suppresses dithering on memory-dependent
             * FORCE_BL draws. Option 2 uses the requested pattern. */
            if(gx_pontilhado&&cd!=3&&(!memory||gx_pontilhado==2))
                mode=(gx_pontilhado==1||cd==1)?RG64_COLOR_DITHER_BAYER:RG64_COLOR_DITHER_MAGIC;
            a.quantized_draws++;
            if(memory)a.memory_blend_draws++;
            if(mode>=RG64_COLOR_DITHER_MAGIC)a.dithered_draws++;
        }
        if(!rg64_set_material_quantization(a.r,mode))return fail("material color quantization");
    }
    /* Preserve target selection and all normal material preparation in A/B
     * modes; change only the explicitly selected test, never depth writes. */
    count_mode((unsigned)kind,s);
    if(!is_rect&&(gx.omL&GX_RM_ZMODE_MASK)==GX_RM_ZMODE_DEC){
        if(a.experiment==OOT_DIAG_DECAL_NO_DEPTH&&s->depth_test&&!s->depth_write){
            s->depth_test=0;a.experiment_changes++;
        }
        if(a.experiment==OOT_DIAG_DECAL_NO_ALPHA&&(m->alpha_compare||m->coverage_times_alpha)){
            m->alpha_compare=0;m->coverage_times_alpha=0;a.experiment_changes++;
        }
    }
    double started=a.profile?oot_gpu_now_ms():0;
    gx_tex_resolve();
    if(a.profile){a.resolve_ms+=oot_gpu_now_ms()-started;a.texture_resolves++;}
    int filter=!copy&&((gx.omH>>12)&3)!=0;
    unsigned mask=3;
    if(a.texture_mask_enabled){
        if(a.mask_w0!=m->combine_w0||a.mask_w1!=m->combine_w1||a.mask_cycles!=m->cycles){
            a.mask_w0=m->combine_w0;a.mask_w1=m->combine_w1;a.mask_cycles=m->cycles;
            a.texture_mask=rg64_material_texture_mask(m);
        }
        mask=a.texture_mask;
    }
    /* Keep donor TMEM resolution intact. Skip GPU uploads/cache lookup
     * only for slots the generated shader cannot sample. */
    if(mask&1u)s->texture=texture(gx.rtex[0]);else if(gx.rtex[0])a.texture_slots_skipped++;
    if(mask&2u)m->texture1=texture(gx.rtex[1]);else if(gx.rtex[1])a.texture_slots_skipped++;
    tile(&m->tile[0],&gx.tile[gx.texTile&7],gx.rtex[0],filter);
    tile(&m->tile[1],&gx.tile[(gx.texTile+1)&7],gx.rtex[1],filter);
    return !a.failed;
}
/* Keep per-primitive diagnostics meaningful even when material preparation
 * is shared. Texture-cache lookups count actual work rather than skipped calls. */
static int triangle_material(rg64_state *s,rg64_material *m){
    if(!tri_run.active)return material(s,m,0,0);
    if(a.failed)return 0;
    unsigned pose=!!a.fi_read_only;
    if(tri_run.valid){
        *s=tri_run.state;*m=tri_run.material;tri_run_hits[pose]++;
        a.approx_depth+=tri_run.depth;a.approx_blend+=tri_run.blend;a.approx_fog+=tri_run.fog;
        a.opaque_blend_draws+=tri_run.opaque;a.selector_supported+=tri_run.selector_ok;
        a.selector_unsupported+=tri_run.selector_fallback;a.texture_slots_skipped+=tri_run.unused;
        return 1;
    }
    int depth=a.approx_depth,blend=a.approx_blend,fog=a.approx_fog;
    uint64_t opaque=a.opaque_blend_draws,ok=a.selector_supported,fallback=a.selector_unsupported,unused=a.texture_slots_skipped;
    if(!material(s,m,0,0))return 0;
    tri_run.state=*s;tri_run.material=*m;tri_run.valid=1;tri_run_prepares[pose]++;
    tri_run.depth=a.approx_depth-depth;tri_run.blend=a.approx_blend-blend;tri_run.fog=a.approx_fog-fog;
    tri_run.opaque=a.opaque_blend_draws-opaque;tri_run.selector_ok=a.selector_supported-ok;
    tri_run.selector_fallback=a.selector_unsupported-fallback;tri_run.unused=a.texture_slots_skipped-unused;
    return 1;
}
static uint8_t byte(float f){return (uint8_t)(f<=0?0:f>=255?255:f+0.5f);}
/* Count only fog-relevant draws: geometry fog or a fog color/alpha
 * selector in an active blender cycle. A configured selector does not
 * prove it contributes to the final pixel. Record the actual mapping. */
static void count_fog(const rg64_state *s,const rg64_material *m,const rg64_vertex v[3]){
    if(!a.fog_trace)return;
    unsigned l=gx.omL,cycles=m->cycles,geom=!!(gx.geom&GX_G_FOG);
    unsigned fog_select=((l>>30)&3u)==3u||((l>>22)&3u)==3u||((l>>26)&3u)==1u;
    if(cycles==2)fog_select|=((l>>28)&3u)==3u||((l>>20)&3u)==3u||((l>>24)&3u)==1u;
    if(!geom&&!fog_select)return;
    FogCount *p=NULL;
    for(unsigned i=0;i<a.fog_count;i++){
        FogCount *f=&a.fog_modes[i];
        if(f->other_l==l&&f->cycles==cycles&&f->geom_fog==geom&&
           f->fog_applied==m->fog_blend&&f->blend==s->blend&&
           f->opaque==m->opaque_after_alpha_test&&f->affine==s->affine_shade){p=f;break;}
    }
    if(!p){
        if(a.fog_count==FOG_LIMIT){a.fog_overflow++;return;}
        p=&a.fog_modes[a.fog_count++];
        *p=(FogCount){.other_l=l,.cycles=cycles,.geom_fog=geom,.fog_applied=m->fog_blend,
            .blend=s->blend,.opaque=m->opaque_after_alpha_test,.affine=s->affine_shade,
            .alpha_min=255,.mul_min=gx.fogMul,.mul_max=gx.fogMul,.off_min=gx.fogOff,
            .off_max=gx.fogOff,.first_task=a.live_epoch};
        memcpy(p->color_min,gx.fogc,4);memcpy(p->color_max,gx.fogc,4);
    }
    for(unsigned i=0;i<3;i++){
        unsigned alpha=v[i].rgba[3];
        if(alpha<p->alpha_min)p->alpha_min=alpha;
        if(alpha>p->alpha_max)p->alpha_max=alpha;
    }
    for(unsigned i=0;i<4;i++){
        if(gx.fogc[i]<p->color_min[i])p->color_min[i]=gx.fogc[i];
        if(gx.fogc[i]>p->color_max[i])p->color_max[i]=gx.fogc[i];
    }
    if(gx.fogMul<p->mul_min)p->mul_min=gx.fogMul;
    if(gx.fogMul>p->mul_max)p->mul_max=gx.fogMul;
    if(gx.fogOff<p->off_min)p->off_min=gx.fogOff;
    if(gx.fogOff>p->off_max)p->off_max=gx.fogOff;
    if(!gx.fogMul&&!gx.fogOff)p->zero_range++;
    p->triangles++;p->last_task=a.live_epoch;
}
static rg64_vertex vertex(float x,float y,float z,float w,float s,float t,const uint8_t rgba[4]){
    const int tw=a.bound_w?a.bound_w:W,th=a.bound_h?a.bound_h:H;
    rg64_vertex v={.position={(x*(2.f/tw)-1.f)*w,(1.f-y*(2.f/th))*w,(2.f*z-1.f)*w,w},.uv={s,t}};
    memcpy(v.rgba,rgba,4);return v;
}
/* Software donor's decal compare permits z <= stored z + zTol. Its
 * zTol uses quarter-pixel screen coordinates, fixed-point slope sum,
 * optional disappearing-path multiplier and 16 units of Z18. Map that
 * tolerance to a bounded constant clip-depth offset on read-only decals.
 * GPU depth is not the donor's compressed Z14; this remains a candidate,
 * not an exact implementation. No coverage or depth-write state changes. */
extern int gx_fix_vanishing_paths;
static float decal_tolerance(const GxVtx *p,const GxVtx *q,const GxVtx *r){
    const GxVtx *v[3]={p,q,r};
    double x[3],y[3],zmin=1.0;
    for(int i=0;i<3;++i){
        x[i]=floor((double)v[i]->sx*4.0+0.5)*0.25;
        y[i]=floor((double)v[i]->sy*4.0+0.5)*0.25;
        zmin=fmin(zmin,fmax(0.0,fmin(1.0,v[i]->sz)));
    }
    double rx1=x[1]-x[0],ry1=y[1]-y[0],rx2=x[2]-x[0],ry2=y[2]-y[0];
    double area=rx1*ry2-rx2*ry1;
    if(!isfinite(area)||fabs(area)<1.0/64.0)return 0.f;
    double dz1=(double)q->sz-p->sz,dz2=(double)r->sz-p->sz;
    double dx=(dz1*ry2-dz2*ry1)/area,dy=(dz2*rx1-dz1*rx2)/area;
    if(!isfinite(dx)||!isfinite(dy))return 0.f;
    const double scale=(double)GX_Z18_SCALE*256.0;
    uint32_t fx=(uint32_t)llround(fmin(4194304.0,fabs(dx)*scale));
    uint32_t fy=(uint32_t)llround(fmin(4194304.0,fabs(dy)*scale));
    unsigned tol=(fx+fy)>>8;
    if(gx_fix_vanishing_paths)tol*=2;
    /* Conservative preview bound prevents a steep/near-degenerate
       triangle from receiving an arbitrarily large visibility change. */
    return (float)fmin(zmin,fmin(1.0/256.0,(tol+16.0)/GX_Z18_SCALE));
}
void oot_gpu_tri(const GxVtx *p,const GxVtx *q,const GxVtx *r){
    if(a.failed)return;
    rg64_state s;rg64_material m;
    if(!triangle_material(&s,&m))return;
    const GxVtx *in[3]={p,q,r};rg64_vertex v[3];
    for(int i=0;i<3;++i){
        const GxVtx *x=in[i];
        if(!isfinite(x->sx)||!isfinite(x->sy)||!isfinite(x->sz)||!isfinite(x->w)||
           !isfinite(x->s)||!isfinite(x->t)||!isfinite(x->r)||!isfinite(x->g)||
           !isfinite(x->b)||!isfinite(x->a)||x->w<=0.f){fail("invalid triangle vertex");return;}
        uint8_t col[4]={byte(x->r),byte(x->g),byte(x->b),byte(x->a)};
        float w=(gx.omH&GX_OMH_PERSP)?x->w:1.f;
        /* RSP screen Z is in viewport units (0..1023). Both CPU depth
         * import and depth queries normalize the full unsigned Z18 range.
         * Use the same units for draw depth: otherwise a .5 decal lands
         * about 128 Z18 units behind its original CPU-restored surface. */
        const float z_scale=(s.depth_test||s.depth_write)?GX_Z18_SCALE/262143.f:1.f;
        float z=fmaxf(0.f,fminf(1.f,x->sz*z_scale));
        /* Match the donor's quarter-pixel RDP edge grid. Shared edges
           quantize identically; retain perspective correction for UV. */
        float sx=a.legacy_raster?x->sx:floorf(x->sx*4.f+0.5f)*0.25f;
        float sy=a.legacy_raster?x->sy:floorf(x->sy*4.f+0.5f)*0.25f;
        v[i]=vertex(sx,sy,z,w,x->s,x->t,col);
    }
    /* Separate hardware-semantics experiment, not a change to Normal/Next.
     * Stochastic modes and non-RGBA16 targets retain the normal path. */
    int use_rdp=a.rdp_raster&&a.live&&!a.preview.phase&&!a.legacy_raster&&
        gx.cimg.siz==2&&gx.cimg.fmt==0&&((gx.omH>>6)&3u)!=2&&
        ((gx.omH>>4)&3u)!=2&&(gx.omL&3u)<2;
    if(a.rdp_raster&&!use_rdp)a.rdp_fallback++;
    if(!use_rdp&&a.experiment==OOT_DIAG_DECAL_TOLERANCE&&s.depth_test&&!s.depth_write&&
       (gx.omL&GX_RM_ZMODE_MASK)==GX_RM_ZMODE_DEC){
        float bias=decal_tolerance(p,q,r);
        if(bias>0.f){
            for(int i=0;i<3;++i){
                float z=fmaxf(0.f,fminf(1.f,in[i]->sz*(GX_Z18_SCALE/262143.f)));
                z-=bias*(GX_Z18_SCALE/262143.f);
                v[i].position[2]=(2.f*fmaxf(0.f,z)-1.f)*v[i].position[3];
            }
            a.experiment_changes++;
        }
    }
    Probe probe={0};
    float zmin=0.f,zmax=0.f;
    if(a.probe_x>=0){
        float x0=fminf(p->sx,fminf(q->sx,r->sx)),x1=fmaxf(p->sx,fmaxf(q->sx,r->sx));
        float y0=fminf(p->sy,fminf(q->sy,r->sy)),y1=fmaxf(p->sy,fmaxf(q->sy,r->sy));
        zmin=fminf(p->sz,fminf(q->sz,r->sz));zmax=fmaxf(p->sz,fmaxf(q->sz,r->sz));
        if(!probe_begin(&probe,x0,y0,x1,y1))return;
    }
    const int resident_decal=!use_rdp&&a.experiment==OOT_DIAG_DECAL_RESIDENT&&s.depth_test&&!s.depth_write&&
                             (gx.omL&GX_RM_ZMODE_MASK)==GX_RM_ZMODE_DEC;
    if(use_rdp){
        memcpy(m.fog_color,gx.fogc,4);
        if(!rg64_draw_rdp_triangle(a.r,&s,&m,v,gx.omH,gx.omL,gx.blendc)){
            fail("projected RDP triangle");return;
        }
        a.rdp_triangles++;
    }else if(!(resident_decal?rg64_submit_resident_decal(a.r,&s,&m,v,3):
                         rg64_submit_material(a.r,&s,&m,v,3))){
        fail(resident_decal?"resident decal submission":"triangle submission");return;
    }
    if(resident_decal)a.experiment_changes++;
    count_fog(&s,&m,v);
    mark_color_write();if(s.depth_write)depth_triangle(p,q,r);
    if(!probe_end(&probe,"triangle",&s,zmin,zmax))return;
    a.triangles++;
}
static void bounds(uint32_t w0,uint32_t w1,int cyc,int b[4]){
    int x0=(w1>>12)&4095,y0=w1&4095,x1=(w0>>12)&4095,y1=w0&4095;
    if(cyc>=GX_CYC_COPY){b[0]=x0>>2;b[1]=y0>>2;b[2]=(x1>>2)+1;b[3]=(y1>>2)+1;}
    else {b[0]=(x0+3)>>2;b[1]=(y0+3)>>2;b[2]=(x1+3)>>2;b[3]=(y1+3)>>2;}
    const int tw=a.preview.phase==2?PW:W,th=a.preview.phase==2?PH:H;
    if(cyc<GX_CYC_COPY&&x1==(tw-1)*4)b[2]=tw;
    if(cyc<GX_CYC_COPY&&y1==(th-1)*4)b[3]=th;
}
static int rect_vertices(rg64_vertex v[6],const int b[4],const uint8_t rgba[4],
                         float fx,float fy,float s0,float t0,float ds,float dt,int flip){
    if(b[2]<=b[0]||b[3]<=b[1])return 0;
    const int index[6][2]={{0,1},{2,1},{2,3},{0,1},{2,3},{0,3}};
    for(int i=0;i<6;++i){
        float x=b[index[i][0]],y=b[index[i][1]];
        /* Software samples at integer pixel coordinates, GL at half pixels. */
        float dx=x-fx-0.5f,dy=y-fy-0.5f;
        v[i]=vertex(x,y,0.f,1.f,s0+(flip?dy*dt:dx*ds),t0+(flip?dx*ds:dy*dt),rgba);
    }
    return 1;
}
/* Player preview is an explicit lifetime, not a second interpretation of
 * the main VI framebuffer's backing address. No guest-memory alias is
 * registered for these transient GPU targets. The game supplies both
 * addresses before its first clear, even before SETZIMG. */
static int preview_fill(const int b[4],uint16_t hi,uint16_t lo){
    if(gx.hrActive||gx.cimgRawW!=PW||gx.cimg.fmt!=0||gx.cimg.siz!=2||hi!=lo)
        return fail("unsupported preview fill format");
    uintptr_t addr=(uintptr_t)gx.cimgRaw;
    int depth=addr==a.preview.depth_addr;
    if(!depth&&addr!=a.preview.color_addr)return fail("unknown preview fill target");
    int x0=b[0]>(int)gx.scissorX0?b[0]:(int)gx.scissorX0;
    int y0=b[1]>(int)gx.scissorY0?b[1]:(int)gx.scissorY0;
    int x1=b[2]<(int)gx.scissorX1?b[2]:(int)gx.scissorX1;
    int y1=b[3]<(int)gx.scissorY1?b[3]:(int)gx.scissorY1;
    int full=x0<=0&&y0<=0&&x1>=PW&&y1>=PH;
    if(!full&&!(depth?a.preview.depth_clear:a.preview.color_clear))
        return fail("partial initial preview clear");
    if(!bind(depth?a.preview.scratch:a.preview.color,depth?a.preview.depth:0)||
       !scissor(x0,y0,x1,y1))return 0;
    if(depth){
        float z=(float)gx_zdecomp(hi>>2)/262143.f;
        if(!rg64_clear(a.r,RG64_CLEAR_DEPTH,NULL,fminf(z,1.f)))return fail("preview depth clear");
        a.preview.depth_clear=1;
    }else{
        uint8_t c[4];rgba16(hi,c);
        float clear[4]={c[0]/255.f,c[1]/255.f,c[2]/255.f,c[3]/255.f};
        if(!rg64_clear(a.r,RG64_CLEAR_COLOR,clear,1.f))return fail("preview color clear");
        a.preview.color_clear=1;
    }
    return 1;
}
void oot_gpu_fill(uint32_t w0,uint32_t w1){
    if(a.failed)return;
    int cyc=(gx.omH>>GX_CYC_SHIFT)&3,b[4];bounds(w0,w1,cyc,b);
    if(b[2]<=b[0]||b[3]<=b[1])return;
    if(cyc==GX_CYC_FILL){
        uint16_t hi=(uint16_t)(gx.fillColor>>16),lo=(uint16_t)gx.fillColor;
        if(a.preview.phase==2){
            if(preview_fill(b,hi,lo))a.rectangles++;
            return;
        }
        if(gx.cimgRawW!=W||gx.cimg.siz!=2||gx.cimg.fmt!=0||gx.hrActive){
            fprintf(stderr,"[zc-fill] rect=%d,%d..%d,%d raw=%08x,%08x\n",b[0],b[1],b[2],b[3],w0,w1);
            fail("unsupported fill target");return;
        }
        if(hi!=lo){fail("alternating fill words not implemented");return;}
        if(gx.cimgRaw&&gx.cimgRaw==gx.zimgRaw){
            fi_discard_clear((uintptr_t)gx.zimgRaw,1,b);
            Img *d=image((uintptr_t)gx.zimgRaw,1);
            if(!d||!init_depth(d))return;
            float z=(float)gx_zdecomp(hi>>2)/262143.f;
            if(!clear_depth(d,fminf(z,1.f),
                b[0]>(int)gx.scissorX0?b[0]:(int)gx.scissorX0,
                b[1]>(int)gx.scissorY0?b[1]:(int)gx.scissorY0,
                b[2]<(int)gx.scissorX1?b[2]:(int)gx.scissorX1,
                b[3]<(int)gx.scissorY1?b[3]:(int)gx.scissorY1))return;
            int index=mark_depth_write();
            depth_tiles(index,a.sc[0],a.sc[1],a.sc[2],a.sc[3],hi>>2==0x3fffu);
            if(probe_hits(b[0],b[1],b[2],b[3])&&probe_budget())
                fprintf(stderr,"Probe: event=%u kind=depth-clear xy=%d,%d cmd=%08x depth=%08x z=%.7g\n",
                    a.probe_events,a.probe_x,a.probe_y,(unsigned)gx.curCmd,
                    (unsigned)(uintptr_t)gx.zimgRaw,fminf(z,1.f));
        }else{
            fi_discard_clear((uintptr_t)gx.cimgRaw,0,b);
            if(!target(0))return;
            uint8_t c[4];rgba16(hi,c);float clear[4]={c[0]/255.f,c[1]/255.f,c[2]/255.f,c[3]/255.f};
            if(!scissor(b[0]>(int)gx.scissorX0?b[0]:(int)gx.scissorX0,
                         b[1]>(int)gx.scissorY0?b[1]:(int)gx.scissorY0,
                         b[2]<(int)gx.scissorX1?b[2]:(int)gx.scissorX1,
                         b[3]<(int)gx.scissorY1?b[3]:(int)gx.scissorY1)){fail("fill scissor");return;}
            Probe probe;
            if(!probe_begin(&probe,b[0],b[1],b[2],b[3]))return;
            if(!rg64_clear(a.r,RG64_CLEAR_COLOR,clear,1.f)){fail("fill rectangle");return;}
            mark_color_write();
            if(!probe_end(&probe,"color-clear",NULL,0.f,0.f))return;
        }
    }else{
        rg64_state s;rg64_material m;rg64_vertex v[6];const uint8_t col[4]={0,0,0,255};
        if(!material(&s,&m,1,0))return;
        if(a.experiment==OOT_DIAG_SKIP_BLENDED_FILL&&s.blend){
            a.experiment_changes++;a.rectangles++;return;
        }
        if(rect_vertices(v,b,col,0,0,0,0,0,0,0)){
            Probe probe;
            if(!probe_begin(&probe,b[0],b[1],b[2],b[3]))return;
            if(!rg64_submit_material(a.r,&s,&m,v,6)){fail("combiner fill");return;}
            mark_color_write();
            if(!probe_end(&probe,"combiner-fill",&s,0.f,0.f))return;
        }
    }
    a.rectangles++;
}
void oot_gpu_rect(uint32_t w0,uint32_t w1,uint32_t h1,uint32_t h2,int flip){
    if(a.failed)return;
    int cyc=(gx.omH>>GX_CYC_SHIFT)&3,b[4],ti=(w1>>24)&7;
    bounds(w0,w1,cyc,b);
    if(b[2]<=b[0]||b[3]<=b[1])return;
    if(gx.texTile!=ti){gx.texTile=ti;gx.texDirty=1;}
    rg64_state s;rg64_material m;rg64_vertex v[6];const uint8_t col[4]={255,255,255,255};
    int copy=cyc==GX_CYC_COPY;
    if(!material(&s,&m,2,copy))return;
    float ds=(float)(int16_t)(h2>>16)/32.f,dt=(float)(int16_t)h2/32.f;
    if(copy)ds*=0.25f;
    float fx=(float)((w1>>12)&4095)*0.25f,fy=(float)(w1&4095)*0.25f;
    if(rect_vertices(v,b,col,fx,fy,(float)(int16_t)(h1>>16),(float)(int16_t)h1,ds,dt,flip)){
        Probe probe;
        if(!probe_begin(&probe,b[0],b[1],b[2],b[3]))return;
        if(!rg64_submit_material(a.r,&s,&m,v,6)){fail("texture rectangle");return;}
        mark_color_write();
        if(!probe_end(&probe,"texture-rectangle",&s,0.f,0.f))return;
    }
    a.rectangles++;
}
/* Layout of uObjBg/uObjScaleBg after the port's native-endian conversion.
 * Keep it fixed-width; never use a host pointer in the guest structure. */
typedef struct {
    uint16_t imageX,imageW;int16_t frameX;uint16_t frameW;
    uint16_t imageY,imageH;int16_t frameY;uint16_t frameH;
    uint32_t imagePtr;
    uint16_t imageLoad;uint8_t imageFmt,imageSiz;
    uint16_t imagePal,imageFlip,scaleW,scaleH;
    int32_t imageYorig;
} OotBg;
_Static_assert(sizeof(OotBg)==36,"S2DEX background wire size");
_Static_assert(offsetof(OotBg,imagePtr)==16,"S2DEX image pointer offset");
_Static_assert(offsetof(OotBg,scaleW)==28,"S2DEX scale offset");
static void bg_palette(uint8_t out[512]){
    for(unsigned i=0;i<256;i++){
        unsigned j=0x800u+i*8u;out[2*i]=gx.tmem[j];out[2*i+1]=gx.tmem[j+1];
    }
}
static uint32_t bg_texture(const OotBg *bg,const uint8_t *src,unsigned w,unsigned h,size_t bytes){
    uint8_t pal[512]={0};
    if(bg->imageFmt==2)bg_palette(pal);
    AdapterResources *cache=texture_resources();
    BgTex *slot=&cache->bg[0];
    for(unsigned i=0;i<MAX_BG;i++){
        BgTex *e=&cache->bg[i];
        if(e->id&&e->w==w&&e->h==h&&e->fmt==bg->imageFmt&&e->siz==bg->imageSiz&&
           e->pal==(bg->imagePal&15u)&&e->bytes==bytes&&!memcmp(e->tlut,pal,sizeof pal)&&
           !memcmp(e->raw,src,bytes)){
            e->age=++cache->age;a.bg_hits++;return e->id;
        }
        if(!e->id||(slot->id&&e->age<slot->age))slot=e;
    }
    size_t count=(size_t)w*h;
    uint8_t *rgba=malloc(count*4),*raw=malloc(bytes);
    if(!rgba||!raw){free(rgba);free(raw);fail("S2DEX background cache allocation");return 0;}
    memcpy(raw,src,bytes);
    for(size_t i=0;i<count;i++){
        unsigned c;
        if(bg->imageFmt==2){
            unsigned idx=bg->imageSiz==0?((i%w)&1?raw[i>>1]&15u:raw[i>>1]>>4):raw[i];
            if(bg->imageSiz==0)idx+=(bg->imagePal&15u)*16u;
            c=be16(pal+idx*2);
        }else if(bg->imageSiz==2)c=be16(raw+2*i);
        else {unsigned v=raw[i]>>3;c=(v<<11)|(v<<6)|(v<<1)|1u;}
        rgba16((uint16_t)c,rgba+4*i);
    }
    uint32_t id=slot->id;
    if(id&&slot->w==w&&slot->h==h){
        if(!rg64_texture_upload(a.r,id,w,h,rgba)){free(raw);free(rgba);fail("S2DEX background update");return 0;}
    }else{
        if(id&&!rg64_texture_delete(a.r,id)){free(raw);free(rgba);fail("S2DEX background eviction");return 0;}
        slot->id=0;
        id=rg64_texture_create(a.r,w,h,rgba);
        if(!id){free(raw);free(rgba);fail("S2DEX background upload");return 0;}
    }
    free(rgba);free(slot->raw);
    *slot=(BgTex){.age=++cache->age,.id=id,.w=w,.h=h,.fmt=bg->imageFmt,
        .siz=bg->imageSiz,.pal=bg->imagePal&15u,.bytes=bytes,.raw=raw};
    memcpy(slot->tlut,pal,sizeof pal);a.bg_uploads++;a.uploads++;return id;
}
void oot_gpu_bg(uint32_t w1,int copy){
    if(a.failed)return;
    const void *ptr=gx_resolve(w1);
    OotBg bg;
    if(!valid_range((uintptr_t)ptr,sizeof bg)){fail("S2DEX background descriptor bounds");return;}
    memcpy(&bg,ptr,sizeof bg);
    const uint8_t *src=gx_resolve(bg.imagePtr);
    unsigned w=bg.imageW>>2,h=bg.imageH>>2;
    if(!w||!h||w>1024||h>1024||
       !((bg.imageFmt==0&&bg.imageSiz==2)||(bg.imageFmt==2&&bg.imageSiz<=1)||
         ((bg.imageFmt==3||bg.imageFmt==4)&&bg.imageSiz==1))||
       (bg.imageSiz==0&&(w&1))||(bg.imageFlip&~1u)){
        fail("unsupported S2DEX background format/dimensions");return;
    }
    size_t count=(size_t)w*h,bytes=bg.imageSiz==0?count/2:bg.imageSiz==2?count*2:count;
    if(!valid_range((uintptr_t)src,bytes)){fail("S2DEX background image bounds");return;}
    rg64_background draw={.x=bg.frameX>>2,.y=bg.frameY>>2,.width=bg.frameW>>2,.height=bg.frameH>>2,
        .origin_s=(uint32_t)(bg.imageX>>5)<<10,.origin_t=(uint32_t)(bg.imageY>>5)<<10,
        .step_s=!copy&&bg.scaleW&&bg.scaleH?bg.scaleW:1024,
        .step_t=!copy&&bg.scaleW&&bg.scaleH?bg.scaleH:1024,
        .flip_x=!!(bg.imageFlip&1),.alpha_test=copy&&!!(gx.omL&3),.force_opaque=!copy};
    if(!draw.width||!draw.height)return;
    if(!target(0))return;
    uint32_t id=0;
    /* Framebuffer-as-background: sample the resident image in GL row order.
       Self-copy needs one GPU-only blit, not a CPU readback. Reject partial
       or differently formatted aliases rather than sample stale guest RAM. */
    for(unsigned i=0;i<a.nc;i++){
        Img *im=&a.color[i];
        uintptr_t q=(uintptr_t)src,b=im->addr;
        if(q<=b?b-q>=bytes:q-b>=W*H*2u)continue;
        if(q!=b||w!=W||h!=H||bg.imageFmt!=0||bg.imageSiz!=2){
            fail("unsupported S2DEX framebuffer alias");return;
        }
        if(!load_color(im))return;
        id=im->id;draw.bottom_up=1;
        if(id==a.bound_c){
            if(!resources.bg_scratch)resources.bg_scratch=rg64_color_create(a.r,W,H);
            if(!resources.bg_scratch||!rg64_copy_color(a.r,resources.bg_scratch,id)){
                fail("S2DEX self-copy");return;
            }
            id=resources.bg_scratch;
        }
        a.bg_resident++;break;
    }
    for(unsigned i=0;i<a.nd;i++){
        uintptr_t q=(uintptr_t)src,b=a.depth[i].addr;
        if(a.depth[i].initialized&&(q<=b?b-q<bytes:q-b<W*H*2u)){fail("S2DEX depth source not implemented");return;}
    }
    if(!id)id=bg_texture(&bg,src,w,h,bytes);
    if(!id||!rg64_draw_background(a.r,id,&draw)){fail("S2DEX background draw");return;}
    mark_color_write();gx.nRect++;a.rectangles++;a.bg_draws++;
}
void oot_gpu_background_stats(uint64_t out[4]){
    out[0]=a.bg_draws;out[1]=a.bg_uploads;out[2]=a.bg_hits;out[3]=a.bg_resident;
}
static int export_color(Img *c){
    if(a.fi_pass)return fail("intermediate framebuffer feedback unsupported");
    if(!c->initialized||!valid_range(c->addr,W*H*2u))return fail("invalid color export");
    uint32_t old_c=a.bound_c,old_d=a.bound_d;
    int old_sc[4];memcpy(old_sc,a.sc,sizeof old_sc);
    /* A/B arms must pay identical opt-in timing overhead. */
    double start=a.export_metrics||a.profile?oot_gpu_now_ms():0;
    /* Read the resident color through READ_FRAMEBUFFER. This preserves
     * the existing target/depth/scissor without two target transitions.
     * The required synchronous CPU export itself is NOT eliminated. */
    if(a.export_direct){
        if(!rg64_read_color_rgba(a.r,c->id,pixel_scratch(),sizeof canonical_pixels))return fail("direct bridge RGBA16 readback");
        a.color_export_direct++;
    }else if(!bind(c->id,0)||!rg64_read_rgba(a.r,pixel_scratch(),sizeof canonical_pixels))return fail("bridge RGBA16 readback");
    uint8_t *dst=(uint8_t*)c->addr;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        const uint8_t *p=pixel_scratch()+4*((H-1-y)*W+x);
        uint16_t v=(uint16_t)(((p[0]>>3)<<11)|((p[1]>>3)<<6)|((p[2]>>3)<<1)|(p[3]>=128));
        dst[2*(y*W+x)]=(uint8_t)(v>>8);dst[2*(y*W+x)+1]=(uint8_t)v;
    }
    c->dirty=0;
    if(!a.export_direct){
        if(!bind(old_c,old_d))return 0;
        if(old_c&&old_sc[0]>=0&&!scissor(old_sc[0],old_sc[1],old_sc[2],old_sc[3]))return 0;
    }
    a.color_exports++;a.color_export_bytes+=W*H*2u;
    if(start){double elapsed=oot_gpu_now_ms()-start;if(elapsed>=0){
        a.color_export_ns+=(uint64_t)(elapsed*1e6);a.color_export_timed++;
    }}
    return 1;
}
static int range_overlap(uintptr_t a0,size_t n,uintptr_t b0,size_t m);
/* The donor stores gx_zcomp(Z18)<<2. Keep the GPU authoritative even
 * after exporting: the bridge may replace its RAM mirror next task.
 * This is donor-visible depth, not reconstructed RDP hidden/DZ bits. */
static int export_depth_tmem(Img *d,unsigned index){
    if(d->export_epoch==a.live_epoch&&d->export_generation==d->generation){
        a.tmem_depth_hits++;return 1;
    }
    if(!valid_range(d->addr,W*H*2u)||a.fi_pass)return fail("depth feedback bounds");
    int far=1;
    for(unsigned y=0;y<H/16;y++)if(a.far_mask[index][y]!=0xfffffu){far=0;break;}
    uint8_t *dst=(uint8_t *)d->addr;
    if(far){
        /* The far mask is conservatively invalidated by every writer. */
        for(size_t i=0;i<W*H;i++){dst[2*i]=0xff;dst[2*i+1]=0xfc;}
        a.tmem_depth_far_exports++;
    }else{
        uint32_t *samples=malloc((size_t)W*H*sizeof *samples);
        if(!samples)return fail("depth feedback allocation");
        int ok=rg64_read_depth18_region(a.r,d->id,0,0,W,H,samples,W*H);
        if(ok)for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++){
            uint32_t v=gx_zcomp(samples[(H-1-y)*W+x])<<2;
            dst[2*(y*W+x)]=(uint8_t)(v>>8);dst[2*(y*W+x)+1]=(uint8_t)v;
        }
        free(samples);if(!ok)return fail("depth feedback readback");
        a.tmem_depth_exports++;
    }
    d->export_epoch=a.live_epoch;d->export_generation=d->generation;return 1;
}
int oot_gpu_reading_range(const void *p,size_t bytes){
    if(a.failed)return 0;
    if(!a.r||!p||!bytes)return 1;
    uintptr_t addr=(uintptr_t)p;
    if(bytes-1>UINTPTR_MAX-addr)return fail("TMEM source range overflow");
    if(a.fi_read_only){
        for(unsigned i=0;i<a.nc;i++)if(range_overlap(addr,bytes,a.color[i].addr,W*H*2u))
            return fail("FI color feedback");
        for(unsigned i=0;i<a.nd;i++)if(range_overlap(addr,bytes,a.depth[i].addr,W*H*2u))
            return fail("FI depth feedback");
    }
    /* Never silently sample stale depth or partially export a mixed
     * unsupported range. Color/depth ownership is checked independently. */
    for(unsigned i=0;i<a.nd;++i)
        if(a.depth[i].initialized&&range_overlap(addr,bytes,a.depth[i].addr,W*H*2u)){
            if(!a.depth_tmem||!a.live){a.tmem_depth_rejects++;return fail("depth-to-TMEM read not enabled");}
            if(!export_depth_tmem(&a.depth[i],i))return 0;
        }
    for(unsigned i=0;i<a.nc;++i){
        Img *im=&a.color[i];
        if(!im->initialized||!range_overlap(addr,bytes,im->addr,W*H*2u))continue;
        if(!a.live)return fail("framebuffer-to-TMEM replay read not implemented");
        /* The bridge may refresh its mirror between tasks. Retain dirty
         * ownership until an explicit parent sync, but avoid rereading
         * an unchanged generation repeatedly within one task. */
        if(!im->dirty)continue;
        if(im->export_epoch==a.live_epoch&&im->export_generation==im->generation){
            a.tmem_export_hits++;continue;
        }
        if(!export_color(im))return 0;
        im->dirty=1;im->export_epoch=a.live_epoch;im->export_generation=im->generation;
        a.tmem_color_exports++;
    }
    return 1;
}
void oot_gpu_reading(const void *p){(void)oot_gpu_reading_range(p,1);}
int oot_gpu_start(rg64 *r){
    if(!r||(a.r&&a.r!=r))return 0;
    memset(&a,0,sizeof a);memset(canonical_pixels,0,sizeof canonical_pixels);a.r=r;a.sc[0]=-1;a.probe_x=-1;a.bound_w=W;a.bound_h=H;
    const char *selectors=getenv("RG64_OOT_BLEND_SELECTORS");
    a.selector_blender=selectors&&!strcmp(selectors,"1");
    const char *memory=getenv("RG64_OOT_MEMORY_BLEND");
    a.memory_blend=memory&&!strcmp(memory,"1");
    const char *metrics=getenv("RG64_RENDERER_METRICS");
    a.export_metrics=metrics&&!strcmp(metrics,"1");
    const char *direct_export=getenv("RG64_OOT_EXPORT_DIRECT");
    a.export_direct=direct_export&&!strcmp(direct_export,"1");
    const char *quantize=getenv("RG64_OOT_COLOR_QUANTIZE");
    a.color_quantize=quantize&&!strcmp(quantize,"1");
    if(a.memory_blend&&!a.selector_blender)
        fprintf(stderr,"[oot-memory-blend] requires RG64_OOT_BLEND_SELECTORS=1\n");
    if(a.color_quantize&&!a.selector_blender)
        fprintf(stderr,"[oot-color-quantize] requires RG64_OOT_BLEND_SELECTORS=1 for supported draws\n");
    const char *idx=getenv("RG64_OOT_TEXTURE_INDEX");
    a.texture_index=!idx||strcmp(idx,"0");
    const char *runs=getenv("RG64_OOT_MATERIAL_RUNS");
    a.material_runs=runs&&!strcmp(runs,"1");oot_gpu_tri_run_end();
    const char *memo=getenv("RG64_OOT_VERTEX_MEMO");
    a.vertex_memo=memo&&!strcmp(memo,"1");oot_gpu_vertex_memo_reset();
    const char *projected=getenv("RG64_OOT_PROJECTED_MEMO");
    a.projected_memo=projected&&!strcmp(projected,"1");
    const char *blocks=getenv("RG64_OOT_COMMAND_BLOCKS");
    a.command_blocks=blocks&&!strcmp(blocks,"1");oot_gpu_command_block_reset();
    const char *mask=getenv("RG64_OOT_TEXTURE_MASK");
    a.texture_mask_enabled=mask&&!strcmp(mask,"1");
    return 1;
}
int oot_gpu_replay_depth(uint32_t address,int keep){
    if(!a.r||a.live||a.fi_pass||a.nd||!valid_range(address,W*H*2u)||
       !rg64_enable_sampled_depth(a.r))return 0;
    a.captured_depth_addr=address;a.captured_depth_keep=!!keep;return 1;
}
int oot_gpu_live_start(rg64 *r){
    if(!r||a.r||!rg64_enable_sampled_depth(r)||!oot_gpu_start(r))return 0;
    a.live=1;const char *trace=getenv("RG64_ZC_TRACE");a.trace=trace&&strcmp(trace,"0");
    const char *depth_tmem=getenv("RG64_OOT_DEPTH_TMEM");a.depth_tmem=depth_tmem&&!strcmp(depth_tmem,"1");
    const char *rdp=getenv("RG64_OOT_RDP_RASTER"),*coverage=getenv("RG64_RDP_COVERAGE");
    a.rdp_raster=rdp&&!strcmp(rdp,"1")&&coverage&&!strcmp(coverage,"1");
    if(rdp&&!strcmp(rdp,"1")&&!a.rdp_raster)
        fprintf(stderr,"[oot-rdp-raster] requires RG64_RDP_COVERAGE=1 before renderer creation\n");
    const char *tiles=getenv("RG64_OOT_DEPTH_TILE_CACHE");
    a.depth_tile_cache=tiles&&!strcmp(tiles,"1");
    const char *regions=getenv("RG64_OOT_DEPTH_REGION_CACHE");
    a.depth_region_cache=a.depth_tile_cache&&regions&&!strcmp(regions,"1");
    const char *minimum=getenv("RG64_OOT_DEPTH_REGION_MIN");
    char *end=NULL;long threshold=minimum?strtol(minimum,&end,10):3;
    a.depth_region_min=threshold>=1&&threshold<=256&&(!minimum||(end&&!*end))?(unsigned)threshold:3;
    const char *verify=getenv("RG64_OOT_DEPTH_VERIFY");
    a.depth_verify=verify&&!strcmp(verify,"1");
    const char *reuse=getenv("RG64_OOT_TEXTURE_REUSE");
    a.texture_reuse=reuse&&!strcmp(reuse,"1");
    const char *fog=getenv("RG64_OOT_FOG_TRACE");
    a.fog_trace=fog&&!strcmp(fog,"1");
    const char *opaque=getenv("RG64_OOT_OPAQUE_BLEND");
    a.opaque_blender=opaque&&!strcmp(opaque,"1");
    if(a.opaque_blender)fprintf(stderr,"[oot-opaque-blend] exact donor pass-through enabled\n");
    const char *restore=getenv("RG64_OOT_RESTORE_DEPTH");
    a.restore_depth=restore&&!strcmp(restore,"1");
    if(a.restore_depth)fprintf(stderr,"[oot-depth-init] experimental CPU depth import enabled\n");
    const char *legacy=getenv("RG64_ZC_LEGACY_RASTER");
    a.legacy_raster=legacy&&!strcmp(legacy,"1");
    const char *blend=getenv("RG64_ZC_LEGACY_BLEND");a.legacy_blender=blend&&!strcmp(blend,"1");
    fprintf(stderr,"[zc-blend] donor_fog_and_dither=%d\n",!a.legacy_blender);
    const char *decal=getenv("RG64_ZC_DECAL_TOLERANCE");
    if(decal&&!strcmp(decal,"1"))a.experiment=OOT_DIAG_DECAL_TOLERANCE;
    if(decal&&!strcmp(decal,"resident"))a.experiment=OOT_DIAG_DECAL_RESIDENT;
    fprintf(stderr,"[zc-raster] affine_shade=%d quarter_pixel=%d decal_experiment=%d\n",
        !a.legacy_raster,!a.legacy_raster,a.experiment);
    return 1;
}
int oot_gpu_live_begin_task(void){
    if(!a.live||a.failed||a.copy_pending)return 0;
    a.triangles=a.rectangles=0;a.live_epoch++;
    return 1;
}
int oot_gpu_live_end_task(void){
    if(!a.live||a.failed||a.copy_pending||a.preview.phase){
        if(a.copy_pending)fail("incomplete resident copy command");
        if(a.preview.phase)fail("incomplete preview command sequence");
        return 0;
    }
    if(!rg64_flush(a.r))return fail("complete live task");
    /* Publication occurs only after all commands of a successful task are
       submitted. Same GL context orders the later presentation draw. This
       is not a CPU wait for GPU completion or a scanout fence. */
    for(unsigned i=0;i<a.nc;i++){
        Img *im=&a.color[i];
        if(im->initialized&&im->dirty&&im->ready_generation!=im->generation){
            im->ready_generation=im->generation;im->ready_task=a.live_epoch;
        }
    }
    return 1;
}
/* A narrow opt-in guest command for full-screen color-to-color copies.
 * Both addresses are encoded in consecutive G_NOOP words, not a native
 * pointer to a mutable game-side descriptor. Used for OoT pause/transition.
 * No general RDP coverage/depth resolve is implied. */
int oot_gpu_resident_copy(uint32_t src,uint32_t dst,int opaque){
    if(!a.live||a.failed||!valid_range(src,W*H*2u)||!valid_range(dst,W*H*2u)||
       (src!=dst&&overlaps(src,dst)))return fail("resident copy bounds/alias");
    Img *s=image(src,0),*d=image_ex(dst,0,0);
    if(!s||!d)return 0;
    if(src==dst){
        if(!opaque)return 1;
        return fail("opaque self-copy unsupported");
    }
    uint32_t old_c=a.bound_c,old_d=a.bound_d;int old_sc[4];memcpy(old_sc,a.sc,sizeof old_sc);
    if(opaque){
        rg64_background b={.width=W,.height=H,.step_s=1024,.step_t=1024,.bottom_up=1,.force_opaque=1};
        if(!bind(d->id,0)||!scissor(0,0,W,H)||!rg64_draw_background(a.r,s->id,&b))
            return fail("opaque resident copy");
    }else if(!rg64_copy_color(a.r,d->id,s->id))return fail("resident copy");
    color_written(d);a.resident_copies++;
    if(!bind(old_c,old_d))return 0;
    if(old_c&&old_sc[0]>=0&&!scissor(old_sc[0],old_sc[1],old_sc[2],old_sc[3]))return 0;
    return 1;
}
static int preview_command(uint32_t tag,uint32_t word){
    uint32_t addr=0x80000000u|(word&0xffffffu);
    switch(tag){
    case 0x5a434004u:
        if(a.preview.phase||!valid_range(addr,PW*PH*2u))return fail("preview begin depth bounds");
        a.preview.phase=1;a.preview.depth_addr=addr;a.preview.valid=0;
        a.preview.color_clear=a.preview.depth_clear=0;return 1;
    case 0x5a434005u:
        if(a.preview.phase!=1||!valid_range(addr,PW*PH*2u)||
           (addr<=a.preview.depth_addr?a.preview.depth_addr-addr:addr-a.preview.depth_addr)<PW*PH*2u)
            return fail("preview begin color bounds/alias");
        a.preview.color_addr=addr;
        if(!a.preview.color)a.preview.color=rg64_color_create(a.r,PW,PH);
        if(!a.preview.depth)a.preview.depth=rg64_depth_create(a.r,PW,PH);
        if(!a.preview.scratch)a.preview.scratch=rg64_color_create(a.r,PW,PH);
        if(!a.preview.color||!a.preview.depth||!a.preview.scratch)return fail("preview allocation");
        a.preview.phase=2;return 1;
    case 0x5a434006u:
        if(a.preview.phase!=2||!a.preview.color_clear||!a.preview.depth_clear||
           !rg64_flush(a.r))return fail("preview incomplete");
        a.preview.phase=0;a.preview.valid=1;
        return bind(0,0);
    case 0x5a434007u: {
        /* The exported texture lives in the actual 4 MiB shared game heap.
           This exceptional 14 KiB transfer is not a presentation readback.
           The GPU never exports the aliased main framebuffer or depth. */
        if(a.preview.phase||!a.preview.valid||!valid_range(addr,PW*PH*2u)||
           addr>0x80400000u-PW*PH*2u)return fail("preview texture export bounds");
        for(unsigned i=0;i<a.nc;i++)if(addr<=a.color[i].addr?
            a.color[i].addr-addr<PW*PH*2u:addr-a.color[i].addr<W*H*2u)
            return fail("preview export aliases VI color");
        for(unsigned i=0;i<a.nd;i++)if(addr<=a.depth[i].addr?
            a.depth[i].addr-addr<PW*PH*2u:addr-a.depth[i].addr<W*H*2u)
            return fail("preview export aliases main depth");
        uint32_t old_c=a.bound_c,old_d=a.bound_d;int old_sc[4];memcpy(old_sc,a.sc,sizeof old_sc);
        if(!bind(a.preview.color,0)||!rg64_read_rgba(a.r,pixel_scratch(),sizeof canonical_pixels))
            return fail("preview texture readback");
        uint8_t *dst=(uint8_t*)(uintptr_t)addr;
        for(int y=0;y<PH;y++)for(int x=0;x<PW;x++){
            const uint8_t *p=pixel_scratch()+4*((PH-1-y)*PW+x);
            uint16_t v=(uint16_t)(((p[0]>>3)<<11)|((p[1]>>3)<<6)|((p[2]>>3)<<1)|(p[3]>=128));
            dst[2*(y*PW+x)]=(uint8_t)(v>>8);dst[2*(y*PW+x)+1]=(uint8_t)v;
        }
        a.preview.exports++;
        if(!bind(old_c,old_d))return 0;
        if(old_c&&old_sc[0]>=0&&!scissor(old_sc[0],old_sc[1],old_sc[2],old_sc[3]))return 0;
        return 1;
    }
    default:return fail("unknown preview tag");
    }
}
void oot_gpu_preview_stats(uint64_t out[2]){out[0]=a.preview.draws;out[1]=a.preview.exports;}
/* Pinned Miyoo gfx_rsp.c calls this optional weak hook for HD backdrop
 * tags 0x54585441/42. The native GLES adapter does not link gfx_hd.c.
 * If a future consumer supplies the hook, leave FI rejection intact. */
extern void gx_hd_logo_mark(int bit,int on) __attribute__((weak));
int oot_gpu_port_command(uint32_t tag,uint32_t word){
    if(a.fi_read_only&&(tag==0x54585441u||tag==0x54585442u)&&!gx_hd_logo_mark){
        fi_inert_markers++;fi_hd_bg_markers++;return 1;
    }
    /* The canonical live path already consumes these donor software
     * markers as inert NOOPs. Allow exactly that subset in readonly FI.
     * All actual resident copies/preview exports and other menu/HD markers
     * remain excluded; report exact tags rather than a single bucket. */
    if(a.fi_read_only&&tag>=0x54585434u&&tag<=0x54585439u){
        fi_inert_markers++;return 1;
    }
    if(a.fi_pass&&((tag>=0x5a434001u&&tag<=0x5a434007u)||
                  (tag>=0x54585434u&&tag<=0x54585444u))){
        const char *why="other_special_marker";
        switch(tag){
        case 0x5a434001u:why="resident_copy_source";break;
        case 0x5a434002u:why="resident_copy_dest";break;
        case 0x5a434003u:why="resident_copy_opaque";break;
        case 0x5a434004u:why="portrait_begin";break;
        case 0x5a434005u:why="portrait_color";break;
        case 0x5a434006u:why="portrait_end";break;
        case 0x5a434007u:why="portrait_export";break;
        case 0x5458543au:why="pause_alpha_begin";break;
        case 0x5458543bu:why="pause_alpha_end";break;
        case 0x5458543cu:why="title_alpha_begin";break;
        case 0x5458543du:why="title_alpha_end";break;
        case 0x5458543eu:why="hd_font_begin";break;
        case 0x5458543fu:why="hd_font_end";break;
        case 0x54585440u:why="file_select_marker";break;
        case 0x54585441u:why="hd_bg_begin";break;
        case 0x54585442u:why="hd_bg_end";break;
        case 0x54585443u:why="hd_title_begin";break;
        case 0x54585444u:why="hd_title_end";break;
        }
        fail(why);return 1;
    }
    /* Donor software high-resolution pause/preview helpers may memcpy stale
       RAM into the active framebuffer. They do not own pixels in live mode.
       The live game emits explicit GPU copy/preview commands instead. */
    if(a.fi_read_only)return 1; /* never run donor CPU/menu/GE helpers */
    if(a.live&&tag>=0x54585434u&&tag<=0x54585439u)return 1;
    if(tag>=0x5a434004u&&tag<=0x5a434007u){
        if(!a.live)fail("preview command outside live mode");
        else preview_command(tag,word);
        return 1;
    }
    if(tag<0x5a434001u||tag>0x5a434003u)return 0;
    if(!a.live){fail("resident copy command outside live mode");return 1;}
    uint32_t address=0x80000000u|(word&0xffffffu);
    if(tag==0x5a434001u){
        if(a.copy_pending||!valid_range(address,W*H*2u))fail("invalid resident copy source");
        else {a.copy_pending=1;a.copy_source=address;}
    }else{
        if(!a.copy_pending)fail("resident copy without source");
        else {a.copy_pending=0;oot_gpu_resident_copy(a.copy_source,address,tag==0x5a434003u);}
    }
    return 1;
}
uint64_t oot_gpu_resident_copies(void){return a.resident_copies;}
int oot_gpu_live_color(uint32_t address,uint32_t *id){
    if(!a.live||a.failed||!id)return 0;
    Img *im=image(address,0);
    if(!im)return 0;
    *id=im->id;return 1;
}
static int range_overlap(uintptr_t a0,size_t n,uintptr_t b0,size_t m){
    return a0<=b0?b0-a0<n:a0-b0<m;
}
int oot_gpu_live_sync(uint32_t address,uint32_t bytes,uint32_t *addresses,unsigned capacity,uint32_t *count){
    if(!a.live||a.failed||!addresses||!count||!bytes||!valid_range(address,bytes))return 0;
    *count=0;
    for(unsigned i=0;i<a.nc;++i){
        Img *im=&a.color[i];
        if(!im->initialized||!range_overlap(address,bytes,im->addr,W*H*2u))continue;
        if(*count>=capacity|| (im->dirty&&!export_color(im)))return fail("live sync color");
        addresses[(*count)++]=(uint32_t)im->addr;
    }
    return 1;
}
int oot_gpu_live_invalidate(uint32_t address,uint32_t bytes){
    if(!a.live||a.failed||!bytes||!valid_range(address,bytes)||!rg64_flush(a.r))return 0;
    /* Caller synchronized a partial CPU write first, or overwrites the
       entire range. The next access uploads fresh CPU-owned color. */
    for(unsigned i=0;i<a.nc;++i)if(range_overlap(address,bytes,a.color[i].addr,W*H*2u)){
        a.color[i].initialized=0;a.color[i].dirty=0;a.color[i].ready_generation=0;
    }
    for(unsigned i=0;i<a.nd;++i)if(range_overlap(address,bytes,a.depth[i].addr,W*H*2u))
        {a.depth[i].initialized=0;a.depth[i].generation=++a.generation;
         memset(a.depth_tile_valid[i],0,sizeof a.depth_tile_valid[i]);
         memset(a.far_mask[i],0,sizeof a.far_mask[i]);}
    return 1;
}
int oot_gpu_live_depth_many(uint32_t address,const int xy[][2],unsigned count,uint32_t *words){
    if(!a.live||a.failed||!xy||!words||!count||count>RG64_DEPTH_BATCH_MAX||!valid_range(address,W*H*2u))return 0;
    for(unsigned j=0;j<count;j++)if(xy[j][0]<0||xy[j][0]>=W||xy[j][1]<0||xy[j][1]>=H)return 0;
    for(unsigned i=0;i<a.nd;i++)if(a.depth[i].addr==address&&a.depth[i].initialized){
        int miss[RG64_DEPTH_BATCH_MAX][2];unsigned index[RG64_DEPTH_BATCH_MAX],n=0;
        unsigned duplicate[RG64_DEPTH_BATCH_MAX],duplicates=0;
        unsigned duplicate_source[RG64_DEPTH_BATCH_MAX];
        uint64_t generation[RG64_DEPTH_BATCH_MAX];
        uint32_t values[RG64_DEPTH_BATCH_MAX];
        for(unsigned j=0;j<count;j++){
            int x=xy[j][0],y=xy[j][1];
            if(a.far_mask[i][(unsigned)y/16]&(1u<<((unsigned)x/16))){
                words[j]=0xfffcu;a.depth_far_hits++;continue;
            }
            uint64_t gen=a.depth[i].generation;
            if(a.depth_tile_cache){
                unsigned tx=(unsigned)x/16,ty=(unsigned)y/16;
                uint32_t bit=1u<<tx;
                if(!(a.depth_tile_valid[i][ty]&bit)){
                    a.depth_tile_generation[i][ty][tx]=gen;
                    a.depth_tile_valid[i][ty]|=bit;
                }
                gen=a.depth_tile_generation[i][ty][tx];
            }
            if(a.depth_region_cache){
                unsigned tx=(unsigned)x/16,ty=(unsigned)y/16;
                int found=0;
                for(unsigned k=0;k<16;k++){
                    if(a.depth_regions[k].address==address&&a.depth_regions[k].tx==tx&&
                       a.depth_regions[k].ty==ty&&a.depth_regions[k].generation==gen){
                        words[j]=a.depth_regions[k].words[(y%16)*16+x%16];
                        a.depth_region_hits++;a.depth_cache_hits++;
                        if(gen!=a.depth[i].generation)a.depth_tile_hits++;
                        found=1;break;
                    }
                }
                if(found)continue;
            }
            unsigned slot=((address>>4)^(unsigned)(x*131+y*17))&63u;
            if(a.depth_cache[slot].address==address&&a.depth_cache[slot].x==x&&
               a.depth_cache[slot].y==y&&a.depth_cache[slot].generation==gen){
                words[j]=a.depth_cache[slot].word;a.depth_cache_hits++;
                if(a.depth_tile_cache&&gen!=a.depth[i].generation)a.depth_tile_hits++;
                continue;
            }
            unsigned k=0;
            for(;k<n;k++)if(miss[k][0]==x&&miss[k][1]==y)break;
            if(k<n){
                duplicate[duplicates]=j;duplicate_source[duplicates++]=k;
                a.depth_duplicate_hits++;continue;
            }
            index[n]=j;miss[n][0]=x;miss[n][1]=y;generation[n]=gen;n++;
        }
        if(n){
            /* Use a rectangular fetch only when every miss is in one tile:
             * one synchronization, exactly as the original point batch.
             * Mixed tiles keep the original sparse batched probe. */
            int region=a.depth_region_cache&&n>=a.depth_region_min;
            unsigned tx=(unsigned)miss[0][0]/16,ty=(unsigned)miss[0][1]/16;
            for(unsigned k=1;k<n;k++)if((unsigned)miss[k][0]/16!=tx||
                (unsigned)miss[k][1]/16!=ty||generation[k]!=generation[0])region=0;
            double started=oot_gpu_now_ms();
            if(region){
                uint32_t tile[256];
                if(!rg64_read_depth18_region(a.r,a.depth[i].id,(int)tx*16,(int)ty*16,16,16,tile,256))
                    return fail("live depth region");
                unsigned slot=a.depth_region_next++%16;
                a.depth_regions[slot].address=address;a.depth_regions[slot].tx=tx;
                a.depth_regions[slot].ty=ty;a.depth_regions[slot].generation=generation[0];
                /* GL readback rows are bottom-up; cache uses N64 top-down. */
                for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)
                    a.depth_regions[slot].words[y*16+x]=(uint16_t)(gx_zcomp(tile[(15-y)*16+x])<<2);
                for(unsigned k=0;k<n;k++)
                    values[k]=tile[(15-miss[k][1]%16)*16+miss[k][0]%16];
                a.depth_region_reads++;a.depth_region_samples+=256;
            }else{
                if(a.depth_region_cache)a.depth_region_sparse++;
                if(!rg64_read_depth18_many(a.r,a.depth[i].id,(const int (*)[2])miss,n,values))return fail("live depth batch");
            }
            double elapsed=oot_gpu_now_ms()-started;
            if(elapsed>=0)a.depth_probe_ns+=(uint64_t)(elapsed*1000000.0);
            a.depth_probe_calls++;a.depth_probe_samples+=n;
        }
        for(unsigned k=0;k<n;k++){
            unsigned j=index[k];int x=xy[j][0],y=xy[j][1];
            words[j]=gx_zcomp(values[k])<<2;
            unsigned slot=((address>>4)^(unsigned)(x*131+y*17))&63u;
            a.depth_cache[slot].address=address;a.depth_cache[slot].x=x;a.depth_cache[slot].y=y;
            a.depth_cache[slot].generation=generation[k];a.depth_cache[slot].word=words[j];
        }
        for(unsigned k=0;k<duplicates;k++)words[duplicate[k]]=words[index[duplicate_source[k]]];
        if(a.depth_verify){
            /* Diagnostic oracle only: independently sample the actual GL
             * depth image even for far/tile/cache hits. Never hide mismatch. */
            uint32_t exact[RG64_DEPTH_BATCH_MAX];
            if(!rg64_read_depth18_many(a.r,a.depth[i].id,xy,count,exact))return fail("depth verification probe");
            a.depth_verify_calls++;
            for(unsigned k=0;k<count;k++)if(words[k]!=(gx_zcomp(exact[k])<<2)){
                fprintf(stderr,"[oot-depth-mismatch] addr=%08x xy=%d,%d cached=%04x exact=%04x task=%llu\n",
                    address,xy[k][0],xy[k][1],words[k],gx_zcomp(exact[k])<<2,(unsigned long long)a.live_epoch);
                return fail("depth cache oracle mismatch");
            }
        }
        return 1;
    }
    for(unsigned j=0;j<count;j++)
        words[j]=be16((const uint8_t*)(uintptr_t)address+2*(xy[j][1]*W+xy[j][0]));
    return 1;
}
int oot_gpu_live_depth(uint32_t address,int x,int y,uint32_t *word){
    const int xy[1][2]={{x,y}};
    return oot_gpu_live_depth_many(address,xy,1,word);
}
int oot_gpu_live_color_generation(uint32_t address,uint32_t *id,uint64_t *generation){
    if(!generation||!oot_gpu_live_color(address,id))return 0;
    for(unsigned i=0;i<a.nc;i++)if(a.color[i].id==*id){*generation=a.color[i].generation;return 1;}
    return 0;
}
int oot_gpu_live_completed_color(uint32_t address,uint32_t *id,uint64_t *generation,uint64_t *task){
    if(!a.live||a.failed||!id||!generation||!task)return 0;
    for(unsigned i=0;i<a.nc;i++){
        Img *im=&a.color[i];
        if(im->addr==address&&im->initialized&&im->ready_generation&&im->ready_generation==im->generation){
            *id=im->id;*generation=im->generation;*task=im->ready_task;return 1;
        }
    }
    return 0; /* Unknown, invalidated or not drawn: never upload stale RAM for VI. */
}
uint64_t oot_gpu_depth_cache_hits(void){return a.depth_cache_hits;}
uint64_t oot_gpu_depth_far_hits(void){return a.depth_far_hits;}
int oot_gpu_live_default_target(void){
    return a.live&&!a.failed&&bind(0,0);
}
int oot_gpu_set_probe(int x,int y){
    if(!a.r||x<0||y<0||x>=W||y>=H)return 0;
    a.probe_x=x;a.probe_y=y;a.probe_events=0;
    a.probe_truncated=a.probe_error=0;return 1;
}
void oot_gpu_clear_live_probe(uint32_t task){
    if(!a.live)return;
    fprintf(stderr,"[native-probe] end task=%u events=%u truncated=%d read_error=%d\n",
            task,a.probe_events,a.probe_truncated,a.probe_error);
    a.probe_x=-1;
}
int oot_gpu_diagnostics(int profile,int inspect,int experiment){
    if(!a.r||experiment<OOT_DIAG_NORMAL||experiment>OOT_DIAG_DECAL_RESIDENT)return 0;
    a.profile=!!profile;a.inspect=!!inspect;a.experiment=experiment;
    return !profile||rg64_profile_begin(a.r);
}
int oot_gpu_release_frame(int keep_resources){
    if(!a.r||a.failed||a.live||!rg64_bind_target(a.r,0,0))return fail("reset target");
    if(!keep_resources){
        for(unsigned i=0;i<MAX_TEX;++i)
            if(resources.tex[i].id&&!rg64_texture_delete(a.r,resources.tex[i].id))
                return fail("reset texture");
        for(unsigned i=0;i<MAX_IMAGES;++i){
            if(resources.color[i]&&!rg64_color_delete(a.r,resources.color[i]))return fail("reset color");
            if(resources.depth[i]&&!rg64_depth_delete(a.r,resources.depth[i]))return fail("reset depth");
        }
        if(resources.scratch&&!rg64_color_delete(a.r,resources.scratch))return fail("reset scratch");
        if(resources.bg_scratch&&!rg64_color_delete(a.r,resources.bg_scratch))return fail("reset background scratch");
        for(unsigned i=0;i<MAX_BG;++i){
            if(resources.bg[i].id&&!rg64_texture_delete(a.r,resources.bg[i].id))return fail("reset background texture");
            free(resources.bg[i].raw);resources.bg[i].raw=NULL;
        }
        memset(&resources,0,sizeof resources);
    }
    /* Retained color/depth storage is not retained framebuffer content. */
    return oot_gpu_start(a.r);
}
const uint8_t *oot_gpu_frame(size_t *size,uint32_t *target){
    if(a.failed||!a.output_addr||!size||!target)return NULL;
    *size=sizeof canonical_pixels;*target=a.output_addr;return pixel_scratch();
}
int oot_gpu_write_ppm(const char *path){
    if(a.failed||!a.output_addr||!path)return fail("no completed image");
    FILE *f=fopen(path,"wb");
    if(!f)return fail("open PPM");
    if(fprintf(f,"P6\n%d %d\n255\n",W,H)<0){fclose(f);return fail("write PPM header");}
    for(int y=H-1;y>=0;--y)for(int x=0;x<W;++x)
        if(fwrite(pixel_scratch()+4*(y*W+x),1,3,f)!=3){fclose(f);return fail("write PPM");}
    if(fclose(f)!=0)return fail("close PPM");
    return 1;
}
int oot_gpu_complete_task(uint32_t *color_id,uint32_t *address){
    if(!color_id||!address||!a.r||a.failed||!a.nc||!rg64_flush(a.r))
        return fail("no completed color image");
    /* Last color target named by the display list, or the last actual color
       image for a task that ends with a depth operation. */
    Img *c=&a.color[a.nc-1];
    for(unsigned i=0;i<a.nc;++i)if(a.color[i].addr==(uintptr_t)gx.cimgRaw)c=&a.color[i];
    if(!fi_materialize(c,0)||!bind(c->id,0))return fail("output target");
    *color_id=c->id;*address=(uint32_t)c->addr;
    return 1;
}
int oot_gpu_export_colors(uint32_t *addresses,unsigned capacity,uint32_t *count,uint32_t *flags){
    if(!a.r||a.failed||!addresses||!count||!flags||capacity<a.nc||!rg64_flush(a.r))
        return fail("bridge color export");
    *count=0;*flags=a.nd?1u:0u;
    for(unsigned i=0;i<a.nc;i++){
        Img *c=&a.color[i];
        if(!valid_range(c->addr,W*H*2u)||!bind(c->id,0)||
           !rg64_read_rgba(a.r,pixel_scratch(),sizeof canonical_pixels))return fail("bridge RGBA16 readback");
        uint8_t *dst=(uint8_t*)c->addr;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            const uint8_t *p=pixel_scratch()+4*((H-1-y)*W+x);
            uint16_t v=(uint16_t)(((p[0]>>3)<<11)|((p[1]>>3)<<6)|((p[2]>>3)<<1)|(p[3]>=128));
            dst[2*(y*W+x)]=(uint8_t)(v>>8);dst[2*(y*W+x)+1]=(uint8_t)v;
        }
        addresses[(*count)++]=(uint32_t)c->addr;
    }
    return 1;
}
int oot_gpu_finish(const char *path,oot_gpu_timing *timing){
    double t=timing?oot_gpu_now_ms():0;
    uint32_t color_id,address;
    if(!oot_gpu_complete_task(&color_id,&address))return 0;
    (void)color_id;
    if(timing){
        timing->flush_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();
        if(!rg64_wait_idle(a.r))return fail("GPU wait");
        timing->wait_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();
    }
    if(!rg64_read_rgba(a.r,pixel_scratch(),sizeof canonical_pixels))return fail("output read");
    if(timing){timing->readback_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    a.output_addr=address;
    if(a.profile){
        rg64_profile p;
        if(!rg64_get_profile(a.r,&p))return fail("profile unavailable");
        printf("Profile host ms: shader_build=%.3f draw_driver=%.3f texture_create=%.3f "
            "target_alloc=%.3f color_upload=%.3f target_bind=%.3f clear=%.3f tex_resolve=%.3f "
            "shader_builds=%llu shader_evictions=%llu texture_creates=%llu texture_bytes=%llu "
            "color_upload_bytes=%llu target_allocs=%llu texture_hits=%llu texture_evictions=%llu "
            "tex_resolve_calls=%llu\n",
            p.shader_build_ns/1e6,p.draw_driver_ns/1e6,p.texture_create_ns/1e6,
            p.target_alloc_ns/1e6,p.color_upload_ns/1e6,p.target_bind_ns/1e6,p.clear_ns/1e6,a.resolve_ms,
            (unsigned long long)p.shader_builds,(unsigned long long)p.shader_evictions,
            (unsigned long long)p.texture_creates,(unsigned long long)p.texture_bytes,
            (unsigned long long)p.color_upload_bytes,(unsigned long long)p.target_allocs,
            (unsigned long long)a.texture_hits,(unsigned long long)a.texture_evictions,
            (unsigned long long)a.texture_resolves);
    }
    if(a.inspect){
        printf("Inspect summary: states=%u overflow=%u color_targets=%u depth_targets=%u commands=%u bad=%u\n",
            a.mode_count,a.mode_overflow,a.nc,a.nd,(unsigned)gx.nCmd,(unsigned)gx.nBad);
        for(unsigned i=0;i<a.mode_count;i++){
            const ModeCount *p=&a.modes[i];
            printf("Inspect state: kind=%u geom=%08x omH=%08x omL=%08x comb=%08x/%08x "
                "depth_test=%u depth_write=%u blend=%u count=%u\n",
                p->kind,(unsigned)p->geom,(unsigned)p->omH,(unsigned)p->omL,
                (unsigned)p->comb0,(unsigned)p->comb1,p->depth_test,p->depth_write,p->blend,p->count);
        }
        for(unsigned i=0;i<256;i++)if(gx.opHist[i])
            printf("Inspect opcode: opcode=%02x count=%u\n",i,(unsigned)gx.opHist[i]);
    }
    if(a.experiment)printf("Experiment: id=%d modified_primitives=%u non_reference=1\n",
        a.experiment,a.experiment_changes);
    printf("Output color target: %08x\n",(unsigned)address);
    if(timing)t=oot_gpu_now_ms();
    if(path&&!oot_gpu_write_ppm(path))return 0;
    if(timing)timing->write_ms=oot_gpu_now_ms()-t;
    if(a.probe_x>=0)fprintf(stderr,"Probe summary: events=%u truncated=%d output_target=%08x\n",
        a.probe_events,a.probe_truncated,(unsigned)address);
    rg64_stats st;
    if(!rg64_get_stats(a.r,&st))return 0;
    printf("GPU preview: triangles=%llu rects=%llu uploads=%llu draws=%llu bytes=%llu readbacks=%llu\n",
        (unsigned long long)a.triangles,(unsigned long long)a.rectangles,(unsigned long long)a.uploads,
        (unsigned long long)st.draw_calls,(unsigned long long)st.upload_bytes,(unsigned long long)st.readbacks);
    printf("Approximations: blend=%d depth=%d fog=%d alpha_dither=%d; not a pixel-exact result\n",
        a.approx_blend,a.approx_depth,a.approx_fog,a.approx_alpha);
    return 1;
}
/* Optional extra pass. Clone the resident target contents into a distinct
 * pool, preserve the canonical adapter and GxState, and never publish a
 * depth or color generation from this pass. Caller maps guest memory
 * privately for its duration. Unsupported operations drop the extra frame.
 * -1 means GL state cannot be restored and the session must stop. */
int oot_gpu_readonly_intermediate(void){return a.fi_read_only;}
static int live_intermediate(uint32_t dl,uint32_t *out_id,uint32_t *out_addr,int read_only,uint32_t hint){
    fi_last_reason=NULL;
    if(!a.live||a.failed||a.fi_pass||a.copy_pending||a.preview.phase||!out_id||!out_addr){fi_reason("adapter_state");return 0;}
    if(read_only){
        if(gx_ge_scanning()){fi_reason("geometry_scan");return 0;}
        if(gx_fast){fi_reason("software_fast_mode");return 0;}
        if(a.rdp_raster||a.memory_blend||a.color_quantize||a.depth_tmem){fi_reason("incompatible_rdp_option");return 0;}
    }
    if(!rg64_flush(a.r)||!rg64_bind_target(a.r,0,0))return -1;
    /* The caller owns a free presentation slot. A guessed guest address
     * affects only storage placement, never the chosen output or draw order.
     * Do not alias any canonical or internal scratch target. */
    int direct=-1;
    if(read_only&&hint){
        for(unsigned i=0;i<a.nc;i++)if(a.color[i].addr==hint){direct=(int)i;break;}
        if(direct>=0&&*out_id){
            for(unsigned i=0;i<MAX_IMAGES;i++)
                if(*out_id==resources.color[i]||*out_id==fi_resources.color[i])direct=-1;
            if(*out_id==resources.scratch||*out_id==fi_resources.scratch||
               *out_id==resources.bg_scratch||*out_id==fi_resources.bg_scratch||
               *out_id==a.preview.color||*out_id==a.preview.scratch)direct=-1;
        }
        if(direct>=0&&!*out_id){*out_id=rg64_color_create(a.r,W,H);if(!*out_id)direct=-1;}
    }
    fi_saved=a;GxState original=gx;AdapterResources normal=resources;
    int solid_alpha=gx_solid_alpha;
    resources=fi_resources;
    const char *opt=getenv("RGDS_NATIVE_FI_OPT");
    fi_lazy=read_only&&(!opt||strcmp(opt,"0"));
    fi_color_pending=fi_depth_pending=0;
    if(read_only)fi_metrics.passes++;
    if(fi_lazy)fi_texture_owner=&normal;
    a.fi_pass=1;a.fi_read_only=read_only;a.trace=0;a.bound_c=a.bound_d=0;a.sc[0]=-1;
    /* Preview commands are explicitly rejected; never alias preview IDs. */
    memset(&a.preview,0,sizeof a.preview);
    memset(a.depth_cache,0,sizeof a.depth_cache);
    memset(a.depth_tile_valid,0,sizeof a.depth_tile_valid);
    memset(a.depth_regions,0,sizeof a.depth_regions);a.depth_region_next=0;
    int ok=1;
    for(unsigned i=0;i<a.nc&&ok;i++){
        if((int)i==direct)a.color[i].id=*out_id;
        else{
            if(!resources.color[i])resources.color[i]=rg64_color_create(a.r,W,H);
            a.color[i].id=resources.color[i];
        }
        ok=a.color[i].id!=0;
        if(ok&&a.color[i].initialized){
            if(fi_lazy)fi_color_pending|=1u<<i;
            else {ok=rg64_copy_color(a.r,a.color[i].id,fi_saved.color[i].id);if(read_only&&ok)fi_metrics.color_copies++;}
        }
    }
    for(unsigned i=0;i<a.nd&&ok;i++){
        if(!resources.depth[i])resources.depth[i]=rg64_depth_create(a.r,W,H);
        a.depth[i].id=resources.depth[i];
        ok=a.depth[i].id!=0;
        if(ok&&a.depth[i].initialized){
            if(fi_lazy)fi_depth_pending|=1u<<i;
            else {ok=rg64_copy_depth(a.r,a.depth[i].id,fi_saved.depth[i].id);if(read_only&&ok)fi_metrics.depth_copies++;}
        }
    }
    if(!ok)fi_reason("snapshot_allocation_or_copy");
    if(ok){
        oot_gpu_reset_cpu_texture_memo();
        ok=oot_gpu_live_begin_task();
        if(ok){
            if(read_only){gx_solid_alpha=0;gx_hr_retarget();}
            else gx_hr_pass_begin();
            ok=gx_render(dl,NULL)==0&&!gx.nBad&&oot_gpu_live_end_task();
        }
    }
    if(!ok&&!fi_last_reason)fi_reason(gx.nBad?"donor_bad_command":"donor_render_or_end");
    uint32_t id=0,addr=0;uint64_t gen=0,task=0;
    if(ok)ok=oot_gpu_complete_task(&id,&addr)&&
        oot_gpu_live_completed_color(addr,&id,&gen,&task)&&task==a.live_epoch;
    if(!ok&&!fi_last_reason)fi_reason("no_completed_pose_color");
    if(ok){
        if(!*out_id)*out_id=rg64_color_create(a.r,W,H);
        if(id==*out_id){if(read_only)fi_output_direct++;}
        else{
            ok=*out_id&&rg64_copy_color(a.r,*out_id,id);
            if(read_only&&ok)fi_output_copies++;
        }
        if(!ok)fi_reason("pose_output_copy");
    }
    for(unsigned i=0;i<MAX_IMAGES;i++){
        if(fi_color_pending&(1u<<i))fi_metrics.color_avoided++;
        if(fi_depth_pending&(1u<<i))fi_metrics.depth_avoided++;
    }
    fi_color_pending=fi_depth_pending=0;
    fi_lazy=0;fi_texture_owner=NULL;
    /* Flush before restoring the canonical target and CPU state. Scratch
     * resources remain resident across passes, never as canonical targets. */
    int restored=rg64_flush(a.r)&&rg64_bind_target(a.r,0,0);
    fi_resources=resources;resources=normal;
    a=fi_saved;gx=original;gx_solid_alpha=solid_alpha;
    oot_gpu_reset_cpu_texture_memo();
    uint32_t c=a.bound_c,d=a.bound_d;int sc[4];memcpy(sc,a.sc,sizeof sc);
    a.bound_c=a.bound_d=0;a.sc[0]=-1;
    if(!restored||!bind(c,d)||(c&&sc[0]>=0&&!scissor(sc[0],sc[1],sc[2],sc[3])))return -1;
    if(ok)*out_addr=addr;
    return ok?1:0;
}
int oot_gpu_live_intermediate(uint32_t dl,uint32_t *id,uint32_t *addr){return live_intermediate(dl,id,addr,0,0);}
int oot_gpu_live_intermediate_readonly(uint32_t dl,uint32_t *id,uint32_t *addr){return live_intermediate(dl,id,addr,1,0);}
int oot_gpu_live_intermediate_slot(uint32_t dl,uint32_t *id,uint32_t *addr,uint32_t hint){
    return live_intermediate(dl,id,addr,1,hint);
}
void oot_gpu_stop(void){
    if(a.command_blocks){uint64_t s[6];oot_gpu_command_block_stats(s);
        fprintf(stderr,"[oot-command-blocks] builds=%llu state_hits=%llu triangle_hits=%llu reused_commands=%llu changed=%llu fallback=%llu\n",
            (unsigned long long)s[0],(unsigned long long)s[1],(unsigned long long)s[2],(unsigned long long)s[3],(unsigned long long)s[4],(unsigned long long)s[5]);}
    oot_gpu_command_block_reset();
    if(a.projected_memo){uint64_t s[3];oot_gpu_projected_stats(s);
        fprintf(stderr,"[oot-projected-memo] lookups=%llu hits=%llu reused_vertices=%llu\n",(unsigned long long)s[0],(unsigned long long)s[1],(unsigned long long)s[2]);}
    if(a.vertex_memo||a.projected_memo){uint64_t stats[3];oot_gpu_vertex_memo_stats(stats);
        fprintf(stderr,"[oot-vertex-memo] lookups=%llu hits=%llu reused_vertices=%llu\n",
            (unsigned long long)stats[0],(unsigned long long)stats[1],(unsigned long long)stats[2]);}
    oot_gpu_vertex_memo_reset();
    if(a.material_runs)fprintf(stderr,"[oot-material-runs] canonical_prepares=%llu canonical_hits=%llu fi_prepares=%llu fi_hits=%llu\n",
        (unsigned long long)tri_run_prepares[0],(unsigned long long)tri_run_hits[0],
        (unsigned long long)tri_run_prepares[1],(unsigned long long)tri_run_hits[1]);
    oot_gpu_tri_run_end();memset(tri_run_prepares,0,sizeof tri_run_prepares);memset(tri_run_hits,0,sizeof tri_run_hits);
    if(fi_metrics.passes)fprintf(stderr,"[oot-fi-output] direct=%llu copied=%llu\n",(unsigned long long)fi_output_direct,(unsigned long long)fi_output_copies);
    fi_output_direct=fi_output_copies=0;
    if(fi_metrics.passes){
        fprintf(stderr,"[native-fi-copy] passes=%llu color_copies=%llu depth_copies=%llu color_avoided=%llu depth_avoided=%llu full_color=%llu full_depth=%llu texture_hits=%llu texture_misses=%llu texture_upload_bytes=%llu\n",
            (unsigned long long)fi_metrics.passes,(unsigned long long)fi_metrics.color_copies,(unsigned long long)fi_metrics.depth_copies,
            (unsigned long long)fi_metrics.color_avoided,(unsigned long long)fi_metrics.depth_avoided,
            (unsigned long long)fi_metrics.full_color,(unsigned long long)fi_metrics.full_depth,
            (unsigned long long)fi_metrics.texture_hits,(unsigned long long)fi_metrics.texture_misses,
            (unsigned long long)fi_metrics.texture_upload_bytes);
    }
    for(unsigned i=0;i<fi_reason_count;i++)fprintf(stderr,"[native-fi-reject] reason=%s count=%llu first_cmd=%08x\n",
        fi_reasons[i].name,(unsigned long long)fi_reasons[i].count,fi_reasons[i].cmd);
    if(fi_reason_overflow)fprintf(stderr,"[native-fi-reject] reason=other count=%llu\n",(unsigned long long)fi_reason_overflow);
    if(fi_inert_markers)fprintf(stderr,"[native-fi-markers] inert=%llu hd_bg=%llu\n",
        (unsigned long long)fi_inert_markers,(unsigned long long)fi_hd_bg_markers);
    fi_inert_markers=fi_hd_bg_markers=0;fi_deadline_ms=0;
    memset(&fi_metrics,0,sizeof fi_metrics);fi_reason_count=0;fi_reason_overflow=0;fi_last_reason=NULL;
    if(a.depth_tmem)fprintf(stderr,"[oot-depth-tmem] exports=%llu far_exports=%llu hits=%llu\n",
        (unsigned long long)a.tmem_depth_exports,(unsigned long long)a.tmem_depth_far_exports,(unsigned long long)a.tmem_depth_hits);
    if(a.rdp_raster)fprintf(stderr,"[oot-rdp-raster] triangles=%llu fallback=%llu (projected diagnostic)\n",
        (unsigned long long)a.rdp_triangles,(unsigned long long)a.rdp_fallback);
    if(a.memory_blend)fprintf(stderr,"[oot-memory-blend] draws=%llu (diagnostic per-primitive copy)\n",
        (unsigned long long)a.memory_blend_draws);
    if(a.color_quantize||a.memory_blend)fprintf(stderr,"[oot-color-quantize] quantized=%llu dithered=%llu\n",
        (unsigned long long)a.quantized_draws,(unsigned long long)a.dithered_draws);
    if(a.texture_mask_enabled)fprintf(stderr,"[oot-texture-mask] skipped_unused_slots=%llu\n",(unsigned long long)a.texture_slots_skipped);
    if(a.selector_blender)fprintf(stderr,"[oot-blend-selectors] supported=%llu fallback=%llu (memory blend approximate)\n",
        (unsigned long long)a.selector_supported,(unsigned long long)a.selector_unsupported);
    if(a.live)fprintf(stderr,"[oot-color-export] count=%llu direct=%llu bytes=%llu timed=%llu wall_ns=%llu\n",
        (unsigned long long)a.color_exports,(unsigned long long)a.color_export_direct,
        (unsigned long long)a.color_export_bytes,(unsigned long long)a.color_export_timed,(unsigned long long)a.color_export_ns);
    if(a.live)fprintf(stderr,"[oot-tmem-feedback] color_exports=%llu generation_hits=%llu depth_rejects=%llu\n",
        (unsigned long long)a.tmem_color_exports,(unsigned long long)a.tmem_export_hits,
        (unsigned long long)a.tmem_depth_rejects);
    if(a.live)fprintf(stderr,"[oot-texture-storage] reuse=%d creates=%llu reuses=%llu bytes=%llu\n",
        a.texture_reuse,(unsigned long long)a.texture_creations,
        (unsigned long long)a.texture_reuses,(unsigned long long)a.texture_upload_bytes);
    if(a.fog_trace){
        fprintf(stderr,"[oot-fog-summary] modes=%u overflow_triangles=%llu opaque_option=%d legacy_blend=%d\n",
            a.fog_count,(unsigned long long)a.fog_overflow,a.opaque_blender,a.legacy_blender);
        for(unsigned i=0;i<a.fog_count;i++){
            const FogCount *p=&a.fog_modes[i];
            fprintf(stderr,"[oot-fog-mode] omL=%08x cycles=%u geom_fog=%u applied=%u blend=%u opaque=%u affine=%u "
                "shade_alpha=%u..%u fog_mul=%d..%d fog_off=%d..%d zero_range=%u "
                "fog_rgba_min=%u,%u,%u,%u fog_rgba_max=%u,%u,%u,%u triangles=%llu tasks=%llu..%llu\n",
                p->other_l,p->cycles,p->geom_fog,p->fog_applied,p->blend,p->opaque,p->affine,
                p->alpha_min,p->alpha_max,p->mul_min,p->mul_max,p->off_min,p->off_max,p->zero_range,
                p->color_min[0],p->color_min[1],p->color_min[2],p->color_min[3],
                p->color_max[0],p->color_max[1],p->color_max[2],p->color_max[3],
                (unsigned long long)p->triangles,(unsigned long long)p->first_task,(unsigned long long)p->last_task);
        }
    }
    if(a.live)fprintf(stderr,"[oot-depth-queries] tile_cache=%d cached=%llu cross_generation=%llu far=%llu duplicates=%llu probe_calls=%llu probe_samples=%llu\n",
        a.depth_tile_cache,(unsigned long long)a.depth_cache_hits,
        (unsigned long long)a.depth_tile_hits,(unsigned long long)a.depth_far_hits,
        (unsigned long long)a.depth_duplicate_hits,(unsigned long long)a.depth_probe_calls,
        (unsigned long long)a.depth_probe_samples);
    if(a.live)fprintf(stderr,"[oot-texture-index] indexed=%d lookups=%llu steps=%llu misses=%llu separate_fi_lookups=%llu separate_fi_steps=%llu separate_fi_misses=%llu\n",a.texture_index,
        (unsigned long long)resources.lookups,(unsigned long long)resources.steps,(unsigned long long)resources.misses,
        (unsigned long long)fi_resources.lookups,(unsigned long long)fi_resources.steps,(unsigned long long)fi_resources.misses);
    if(a.live)fprintf(stderr,"[oot-depth-policy] region_min=%u sparse_calls=%llu\n",a.depth_region_min,(unsigned long long)a.depth_region_sparse);
    if(a.live)fprintf(stderr,"[oot-depth-cost] region_cache=%d region_reads=%llu region_hits=%llu region_samples=%llu verify_calls=%llu probe_wall_ms=%.3f\n",
        a.depth_region_cache,(unsigned long long)a.depth_region_reads,(unsigned long long)a.depth_region_hits,
        (unsigned long long)a.depth_region_samples,(unsigned long long)a.depth_verify_calls,a.depth_probe_ns/1e6);
    if(a.experiment==OOT_DIAG_DECAL_RESIDENT)
        fprintf(stderr,"[oot-resident-decal] submitted=%u depth_blits=%llu\n",
            a.experiment_changes,(unsigned long long)rg64_decal_depth_blits(a.r));
    if(a.opaque_blender)fprintf(stderr,"[oot-opaque-blend] corrected_draws=%llu\n",
        (unsigned long long)a.opaque_blend_draws);
    if(a.restore_depth)fprintf(stderr,"[oot-depth-init] imports=%llu skipped_dirty_alias=%llu\n",
        (unsigned long long)a.depth_imports,(unsigned long long)a.depth_import_skipped);
    if(a.captured_depth_addr)fprintf(stderr,"[oot-replay-depth] mode=%s initial=%08x imports=%llu\n",
        a.captured_depth_keep?"keep":"far",a.captured_depth_addr,(unsigned long long)a.depth_imports);
    if(a.r)rg64_destroy(a.r);
    for(unsigned i=0;i<MAX_BG;++i){free(resources.bg[i].raw);free(fi_resources.bg[i].raw);}
    memset(&resources,0,sizeof resources);memset(&fi_resources,0,sizeof fi_resources);
    memset(&a,0,sizeof a);
}
