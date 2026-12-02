#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define BASE 0x80000000u
#define SPAN (4u<<20)
#define FB (BASE+0x10000u)
#define Z (BASE+0x40000u)
#define REF (BASE+0x70000u)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"depth init test line %d: %s\n",__LINE__,#x);goto done;}}while(0)
static void set16(uint8_t *p,uint32_t v){p[0]=v>>8;p[1]=v;}
static uint16_t get16(const uint8_t *p){return (uint16_t)(p[0]<<8|p[1]);}
static unsigned pixel(int x,int y){return 2u*(320u*(unsigned)y+(unsigned)x);}
static void select_fb(uint32_t addr){
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)addr;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.zimgRaw=gx.zimg=(uint8_t*)(uintptr_t)Z;
    gx.maxYc=gx.maxYz=239;gx.hrActive=0;gx.cle=0;
}
static void draw_quad(const GxVtx v[4]){
    oot_gpu_tri(&v[0],&v[1],&v[2]);oot_gpu_tri(&v[0],&v[2],&v[3]);
}
static void draw_resident_floor(const GxVtx v[4],unsigned zbase,int slope){
    GxVtx f[4];
    memcpy(f,v,sizeof f);
    gx.texDirty=0;gx.rtex[0]=gx.rtex[1]=NULL;
    gx.omH=0;gx.omL=GX_RM_Z_CMP|GX_RM_Z_UPD;
    gx.combW0=(15u<<5)|31u;
    gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u;
    for(unsigned i=0;i<4;i++){
        f[i].r=f[i].g=0;f[i].b=f[i].a=255;
        f[i].sz=(zbase+slope*f[i].sx)/GX_Z18_SCALE;
    }
    draw_quad(f);
    f[1].sx=f[2].sx=160;
    for(unsigned i=0;i<4;i++)f[i].sz=(zbase-512+slope*f[i].sx)/GX_Z18_SCALE;
    draw_quad(f);
}
static void set_shadow_material(uint32_t shadow_mode){
    gx.omH=GX_CYC_2<<GX_CYC_SHIFT;
    gx.omL=shadow_mode;
    /* RGB black with alpha 128 from primitive in both cycles. */
    gx.combW0=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9)|(15u<<5)|31u;
    gx.combW1=(15u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(3u<<15)|
              (7u<<12)|(3u<<9)|(3u<<6)|(7u<<3)|3u;
    memset(gx.prim,0,4);gx.prim[3]=128;
    gx.fogc[0]=64;gx.fogc[1]=gx.fogc[2]=0;
}
/* Synthetic point-sampled texels, not a game asset or display list.
 * Keep texture lookup in both pixel pipelines, even when testing depth. */
static uint32_t road_pixels[]={0xff2040a0u,0xff60a040u};
static GxTex road_texture={
    .w=1,.h=2,.clipw=1,.cliph=2,.px=road_pixels,.key=0x5445535450415448ull,
};
static void set_test_material(uint32_t shadow_mode,int textured){
    if(!textured){set_shadow_material(shadow_mode);return;}
    gx.omH=0;
    gx.omL=shadow_mode&(GX_RM_Z_CMP|GX_RM_ZMODE_MASK);
    gx.combW0=(15u<<5)|31u;
    gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(1u<<6)|(7u<<3)|1u;
    gx.texTile=0;gx.texDirty=0;
    gx.tile[0]=(GxTile){.cms=2,.cmt=2};
    gx.rtex[0]=&road_texture;gx.rtex[1]=NULL;
}
int main(int argc,char **argv){
    int legacy=argc==2&&!strcmp(argv[1],"--legacy"),rc=1,started=0;
    const int region=argc==2&&!strcmp(argv[1],"--region-cache");
    const int verify=argc==2&&!strcmp(argv[1],"--depth-verify");
    const int adaptive=argc==2&&!strcmp(argv[1],"--region-adaptive");
    const int tilecache=region||verify||adaptive||(argc==2&&!strcmp(argv[1],"--tile-cache"));
    const int texture_mask=argc==2&&!strcmp(argv[1],"--texture-mask");
    const int texture_reuse=argc==2&&!strcmp(argv[1],"--texture-reuse");
    const int texture_cache=texture_reuse||(argc==2&&!strcmp(argv[1],"--texture-cache"));
    const int next=argc==2&&(!strcmp(argv[1],"--next-shadow")||!strcmp(argv[1],"--next-path"));
    const int textured=argc==2&&(!strcmp(argv[1],"--resident-path")||!strcmp(argv[1],"--next-path"));
    const int sloped=textured||(argc==2&&!strcmp(argv[1],"--resident-slope"));
    const int resident=next||sloped||(argc==2&&!strcmp(argv[1],"--resident-shadow"));
    rg64 *r=NULL;
    void *mem=mmap((void*)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(mem==(void*)(uintptr_t)BASE);
    if(legacy||resident)CHECK(!unsetenv("RG64_OOT_RESTORE_DEPTH"));
    else CHECK(!setenv("RG64_OOT_RESTORE_DEPTH","1",1));
    uint8_t *fb=(void*)(uintptr_t)FB,*ref=(void*)(uintptr_t)REF,*z=(void*)(uintptr_t)Z;
    gx_ram_end=BASE+SPAN;gx_rdp_init();
    gx_fast=0;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_pontilhado=0;
    gx.geom=GX_G_ZBUFFER;gx.omH=0;gx.omL=GX_RM_Z_CMP;
    gx.scissorX0=gx.scissorY0=0;gx.scissorX1=320;gx.scissorY1=240;
    gx.combW0=(15u<<5)|31u;
    gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u;
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    const int xy[4][2]={{80,70},{240,70},{80,170},{240,170}};
    const int shade[4]={255,0,0,255};
    const float pos[3][2]={{0,0},{320,0},{160,320}};
    /* Keep all probe positions inside a full-screen rectangle (2 triangles). */
    GxVtx v[4]={{0}};
    (void)pos;
    v[0].sx=0;v[0].sy=0;v[1].sx=320;v[1].sy=0;
    v[2].sx=320;v[2].sy=240;v[3].sx=0;v[3].sy=240;
    for(unsigned i=0;i<4;i++){v[i].sz=.5f;v[i].w=1;v[i].r=v[i].a=255;}
    if(texture_mask){
        memset(fb,0,320*240*2);select_fb(FB);
        gx.geom=0;gx.omL=0;gx.omH=0;
        gx.texTile=0;gx.tile[0]=gx.tile[1]=(GxTile){.cms=2,.cmt=2};
        uint32_t red=0xff0000ffu,green=0xff00ff00u;
        GxTex t0={.w=1,.h=1,.clipw=1,.cliph=1,.px=&red,.key=1},
              t1={.w=1,.h=1,.clipw=1,.cliph=1,.px=&green,.key=2};
        CHECK(rg64_profile_begin(r)&&oot_gpu_live_begin_task());
        gx.texDirty=0;gx.rtex[0]=&t0;gx.rtex[1]=&t1;
        /* SHADE samples neither texture. */
        draw_quad(v);
        rg64_profile profile;
        CHECK(rg64_flush(r)&&rg64_get_profile(r,&profile)&&profile.texture_creates==0);
        /* In two-cycle mode the final TEXEL0 samples physical slot 1.
         * First cycle selects shade; both RGB and alpha select TEXEL0 in second. */
        gx.omH=GX_CYC_2<<GX_CYC_SHIFT;
        gx.combW0=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9)|(15u<<5)|31u;
        gx.combW1=(15u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(4u<<15)|(7u<<12)|(4u<<9)|(1u<<6)|(7u<<3)|1u;
        draw_quad(v);
        CHECK(oot_gpu_live_end_task()&&rg64_get_profile(r,&profile)&&profile.texture_creates==1&&profile.texture_bytes==4);
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
        CHECK(get16(fb+pixel(160,120))==0x07c1u);
        puts("unused texture slots skipped; two-cycle TEXEL0 remap retained");rc=0;goto done;
    }
    if(texture_cache){
        memset(fb,0,320*240*2);
        select_fb(FB);
        gx.geom=0;gx.omL=0;gx.omH=0;
        gx.combW0=(15u<<5)|31u;
        gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(1u<<6)|(7u<<3)|1u;
        gx.texTile=0;gx.tile[0]=(GxTile){.cms=2,.cmt=2};
        uint32_t texel=0xff0000ffu;
        GxTex tex={.w=1,.h=1,.clipw=1,.cliph=1,.px=&texel};
        CHECK(rg64_profile_begin(r)&&oot_gpu_live_begin_task());
        /* The bounded donor cache has 128 slots. Fill it, force one
         * same-size eviction, and submit the last key again (cache hit). */
        for(unsigned i=0;i<130;i++){
            unsigned k=i<129?i:128;
            tex.key=(uint64_t)k+1;
            texel=k&1?0xffff0000u:0xff0000ffu;
            gx.texDirty=0;gx.rtex[0]=&tex;gx.rtex[1]=NULL;
            draw_quad(v);
        }
        CHECK(oot_gpu_live_end_task());
        rg64_profile profile;
        CHECK(rg64_get_profile(r,&profile));
        CHECK(profile.texture_creates==(texture_reuse?128u:129u)&&profile.texture_bytes==129u*4u);
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
        CHECK(get16(fb+pixel(160,120))==0xf801u);
        fprintf(stderr,"texture LRU creates=%llu bytes=%llu\n",
            (unsigned long long)profile.texture_creates,(unsigned long long)profile.texture_bytes);
        rc=0;goto done;
    }
    if(tilecache){
        memset(fb,0,320*240*2);
        for(unsigned i=0;i<320u*240u;i++)set16(z+2*i,0xfffcu);
        select_fb(FB);
        CHECK(oot_gpu_live_begin_task());
        gx.omL=GX_RM_Z_CMP|GX_RM_Z_UPD;
        draw_quad(v);CHECK(oot_gpu_live_end_task());
        const int probe[3][2]={{240,70},{240,70},{240,70}};
        uint32_t words[3];rg64_stats before,after;
        CHECK(rg64_get_stats(r,&before));
        CHECK(oot_gpu_live_depth_many(Z,probe,3,words));
        CHECK(words[0]==words[1]&&words[1]==words[2]&&words[0]!=0xfffcu);
        uint32_t initial=words[0];
        const unsigned oracle=verify?1u:0u;
        CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1+oracle);
        if(adaptive){
            const int nearby[3][2]={{241,71},{242,78},{243,72}};
            before=after;
            CHECK(oot_gpu_live_depth_many(Z,nearby,3,words)&&words[0]==initial&&words[1]==initial&&words[2]==initial);
            CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1);
            const int hit[1][2]={{245,73}};
            before=after;
            CHECK(oot_gpu_live_depth_many(Z,hit,1,words)&&words[0]==initial);
            CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks);
        }
        if(region){
            /* Same stamp, new point in the same tile. No new readback. */
            const int nearby[2][2]={{241,71},{242,78}};
            before=after;
            CHECK(oot_gpu_live_depth_many(Z,nearby,2,words)&&words[0]==initial&&words[1]==initial);
            CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks);
        }
        before=after;
        /* A disjoint left-half depth writer must not invalidate the
         * sampled right-half tile. The answer still belongs to this task. */
        CHECK(oot_gpu_live_begin_task());
        GxVtx left[4];memcpy(left,v,sizeof left);
        left[1].sx=left[2].sx=128;
        for(unsigned j=0;j<4;j++)left[j].sz=.25f;
        draw_quad(left);CHECK(oot_gpu_live_end_task());
        CHECK(oot_gpu_live_depth_many(Z,probe,3,words)&&words[0]==initial);
        CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+oracle);
        /* Updating the sampled tile must invalidate and fetch current Z. */
        CHECK(oot_gpu_live_begin_task());
        for(unsigned j=0;j<4;j++)v[j].sz=.125f;
        draw_quad(v);CHECK(oot_gpu_live_end_task());
        CHECK(rg64_get_stats(r,&before));
        CHECK(oot_gpu_live_depth_many(Z,probe,3,words)&&words[0]!=initial&&words[0]==words[2]);
        CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1+oracle);
        /* A whole CPU invalidation followed by RAM import must never
         * inherit the tile stamp or an old answer. */
        CHECK(oot_gpu_live_invalidate(Z,320*240*2));
        for(unsigned j=0;j<320u*240u;j++)set16(z+2*j,gx_zcomp(65536u)<<2);
        CHECK(oot_gpu_live_begin_task());
        gx.omL=GX_RM_Z_CMP;
        for(unsigned j=0;j<4;j++)v[j].sz=.9f;
        draw_quad(v);CHECK(oot_gpu_live_end_task());
        CHECK(oot_gpu_live_depth_many(Z,probe,3,words)&&words[0]==(gx_zcomp(65536u)<<2));
        CHECK(rg64_get_stats(r,&before)&&before.readbacks==after.readbacks+1+oracle);
        CHECK(oot_gpu_depth_cache_hits()>=3);
        if(region||verify||adaptive){
            /* Import nonuniform depth with distinct rows inside one tile.
             * The region path must preserve top-down point coordinates. */
            CHECK(oot_gpu_live_invalidate(Z,320*240*2));
            for(unsigned y=0;y<240;y++)for(unsigned x=0;x<320;x++)
                set16(z+pixel((int)x,(int)y),gx_zcomp(32768u+2048u*(y%16)+128u*(x%16))<<2);
            CHECK(oot_gpu_live_begin_task());
            gx.omL=GX_RM_Z_CMP;
            for(unsigned j=0;j<4;j++)v[j].sz=.9f;
            draw_quad(v);CHECK(oot_gpu_live_end_task());
            const int distinct[3][2]={{240,64},{244,71},{249,79}};
            CHECK(oot_gpu_live_depth_many(Z,distinct,3,words));
            for(unsigned j=0;j<3;j++)CHECK(words[j]==get16(z+pixel(distinct[j][0],distinct[j][1])));
            CHECK(words[0]!=words[2]);
        }
        puts("tile depth cache: duplicates, disjoint draw, invalidation and RAM import passed");
        rc=0;goto done;
    }
    if(!resident)for(int pass=0;pass<2;pass++){
        /* CPU owns both complete ranges before writing. */
        CHECK(oot_gpu_live_invalidate(FB,320*240*2));
        CHECK(oot_gpu_live_invalidate(Z,320*240*2));
        for(int y=0;y<240;y++)for(int x=0;x<320;x++){
            unsigned i=pixel(x,y);
            /* Distinct rows and columns detect vertical upload inversion.
             * Change the pattern between passes to test invalidation. */
            int near=((y<120)^(x<160)^pass);
            uint32_t z18=near?65536u:196608u;
            set16(z+i,(gx_zcomp(z18)<<2)|3u);
            set16(fb+i,0x003f);set16(ref+i,0x003f);
        }
        select_fb(REF);gx_pipe_begin();
        for(unsigned i=0;i<4;i++)gx_pipe_px(xy[i][0],xy[i][1],131072,1,0,shade,0,0);
        select_fb(FB);CHECK(oot_gpu_live_begin_task());
        oot_gpu_tri(&v[0],&v[1],&v[2]);oot_gpu_tri(&v[0],&v[2],&v[3]);
        CHECK(oot_gpu_live_end_task());
        rg64_stats stats;CHECK(rg64_get_stats(r,&stats));
        CHECK(stats.readbacks==(uint64_t)pass*(legacy?1:2));
        uint32_t words[4];CHECK(oot_gpu_live_depth_many(Z,xy,4,words));
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
        for(unsigned i=0;i<4;i++){
            unsigned p=pixel(xy[i][0],xy[i][1]);
            uint16_t want=get16(ref+p),got=get16(fb+p);
            CHECK(want==0x003f||want==0xf801);
            if(legacy){CHECK(words[i]==0xfffc&&got==0xf801);}
            else {CHECK(words[i]==(get16(z+p)&0xfffcu));CHECK(got==want);}
        }
    }
    /* OoT's viewport Z maxima are 0..1023, the donor converts that
     * to 18-bit sample units with 1023*256, not the D24 range max. A
     * half-depth decal on a CPU-restored floor must not be pushed behind
     * the floor by the conversion itself. Test both sides of the limit. */
    if(!legacy&&!resident){
        CHECK(oot_gpu_live_invalidate(FB,320*240*2));
        CHECK(oot_gpu_live_invalidate(Z,320*240*2));
        const int z18=(int)(.5f*GX_Z18_SCALE);
        for(int y=0;y<240;y++)for(int x=0;x<320;x++){
            unsigned i=pixel(x,y);
            unsigned z14=gx_zcomp((unsigned)(z18+(x<160?-128:64)));
            set16(z+i,z14<<2);
            set16(fb+i,0x003f);set16(ref+i,0x003f);
        }
        gx.omL=GX_RM_Z_CMP|GX_RM_ZMODE_DEC;
        select_fb(REF);gx_pipe_begin();
        for(unsigned i=0;i<4;i++)gx_pipe_px(xy[i][0],xy[i][1],z18,1,16,shade,0,0);
        select_fb(FB);CHECK(oot_gpu_live_begin_task());
        oot_gpu_tri(&v[0],&v[1],&v[2]);oot_gpu_tri(&v[0],&v[2],&v[3]);
        CHECK(oot_gpu_live_end_task());
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
        for(unsigned i=0;i<4;i++){
            unsigned p=pixel(xy[i][0],xy[i][1]);
            CHECK(get16(ref+p)==(xy[i][0]<160?0x003f:0xf801));
            CHECK(get16(fb+p)==get16(ref+p));
        }
    }
    if(!legacy){
        /* SETUPDL_44 uses FOG_SHADE_A + ZB_OVL_SURF2 for actor shadows.
         * Substitute a constant source alpha for the shadow texture; this
         * tests visibility and the two-cycle blend, not TMEM or coverage.
         * Eight Z18 units of movement must not toggle the shadow. A closer
         * foreground surface must still occlude it in both frames. */
        const unsigned zbase=gx_zdecomp(gx_zcomp((unsigned)(.5f*GX_Z18_SCALE)));
        const uint32_t shadow_mode=(3u<<30)|(2u<<26)|(1u<<20)|
                                   0x0340u| /* IM_RD | CVG_DST_SAVE */
                                   GX_RM_FORCE_BL|GX_RM_Z_CMP|GX_RM_ZMODE_DEC;
        const int shadow_shade[4]={255,255,255,128};
        const int slope=sloped?16:0;
        /* 96 exceeds slope allowance; 40 is inside the allowance but
         * crosses a packed Z14 step for the ordinary-depth control. */
        const int offsets[]={sloped?-24:-8,sloped?24:8,96,next&&!sloped?80:40,-96};
        const unsigned cases=next?5:sloped?4:2;
        for(int bias=next?2:0;bias<=(next?2:1);bias++)for(unsigned n=0;n<cases;n++){
            const int delta=offsets[n],ordinary=n==3;
            const uint32_t mode=ordinary?(shadow_mode&~GX_RM_ZMODE_MASK):shadow_mode;
            CHECK(oot_gpu_diagnostics(0,0,next?OOT_DIAG_DECAL_RESIDENT:bias?OOT_DIAG_DECAL_TOLERANCE:OOT_DIAG_NORMAL));
            CHECK(oot_gpu_live_invalidate(FB,320*240*2));
            CHECK(oot_gpu_live_invalidate(Z,320*240*2));
            for(int y=0;y<240;y++)for(int x=0;x<320;x++){
                unsigned i=pixel(x,y);
                set16(z+i,gx_zcomp(zbase+slope*x-(x<160?512:0))<<2);
                set16(fb+i,0x003f);set16(ref+i,0x003f);
            }
            set_test_material(mode,textured);
            const int z18=(int)zbase+delta;
            for(unsigned i=0;i<4;i++){v[i].sz=(z18+slope*v[i].sx)/GX_Z18_SCALE;v[i].a=128;v[i].t=v[i].sy*(64.f/240.f);}
            select_fb(REF);gx_pipe_begin();
            for(unsigned i=0;i<4;i++)gx_pipe_px(xy[i][0],xy[i][1],z18+slope*xy[i][0],1,16+2*slope,shadow_shade,0,xy[i][1]*(64.f/240.f));
            if(resident){
                /* Do not seed GLES depth from guest RAM, nor read back
                 * between the floor task and the overlay task. */
                memset(z,0,320*240*2);
                select_fb(FB);
                rg64_stats before,after;
                CHECK(rg64_get_stats(r,&before));
                CHECK(oot_gpu_live_begin_task());
                draw_resident_floor(v,zbase,slope);
                CHECK(oot_gpu_live_end_task());
                CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks);
            }
            set_test_material(mode,textured);
            select_fb(FB);CHECK(oot_gpu_live_begin_task());
            rg64_stats before_decal,after_decal;
            CHECK(rg64_get_stats(r,&before_decal));
            draw_quad(v);
            CHECK(oot_gpu_live_end_task());
            CHECK(rg64_get_stats(r,&after_decal)&&after_decal.readbacks==before_decal.readbacks);
            if(next)CHECK(after_decal.draw_calls==before_decal.draw_calls+1);
            uint32_t addresses[16];unsigned count=0;
            CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
            uint32_t depths[4];CHECK(oot_gpu_live_depth_many(Z,xy,4,depths));
            for(unsigned i=0;i<4;i++){
                const int occluded=xy[i][0]<160;
                const unsigned p=pixel(xy[i][0],xy[i][1]);
                const uint16_t want=get16(ref+p)&0xfffeu,got=get16(fb+p)&0xfffeu;
                const uint16_t visible=textured?(xy[i][1]<120?0xa208u:0x4518u):0x101eu;
                if(next)fprintf(stderr,"next case=%u delta=%d xy=%d,%d donor=%04x GLES=%04x\n",n,delta,xy[i][0],xy[i][1],want,got);
                CHECK(want==(occluded||n==2||n==3?0x003eu:visible));
                CHECK(got==((next&&n==4)||(!bias&&delta>0)?0x003eu:want));
                const uint32_t expected_depth=resident?
                    gx_zcomp(zbase+slope*xy[i][0]+slope/2-(occluded?512:0))<<2:get16(z+p);
                CHECK(depths[i]==expected_depth); /* Read-only decal. */
            }
        }
    }
    puts(textured?"Textured path over resident sloped depth passed":sloped?"Sloped resident depth: decal and ordinary-depth controls passed":resident?"Two-task resident floor reproduces depth-edge shadow flicker":legacy?"Legacy far-depth mismatch reproduced against software reference":
                "Imported depth matches donor occlusion and CPU depth queries across invalidation");
    rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(mem!=MAP_FAILED)munmap(mem,SPAN);
    return rc;
}
