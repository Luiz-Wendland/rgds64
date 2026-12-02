/* Selector decoder adapted directly from cacuracaptors' OOT Miyoo renderer,
 * port/gfx/gfx_tri.c, via oot-rgds-test fea05984f4ba56a80c3554409e8fe21583e864d1.
 * Copyright (c) 2026 cacuracaptors. MIT; see third_party/oot-miyoo-LICENSE.txt.
 * GPU code generation and context-independent API are RGDS64 adaptations. */
#include "combiner.h"
#include "rdp_shader.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint8_t idx_rgb(int kind, int sel, int ch) {
    switch (kind) {
        case 0: /* a */
            switch (sel) {
                case 0: return (uint8_t)(V_COMB + ch);
                case 1: return (uint8_t)(V_T0 + ch);
                case 2: return (uint8_t)(V_T1 + ch);
                case 3: return (uint8_t)(V_PRIM + ch);
                case 4: return (uint8_t)(V_SHADE + ch);
                case 5: return (uint8_t)(V_ENV + ch);
                case 6: return V_ONE;
                case 7: return V_NOISE;
                default: return V_ZERO;
            }
        case 1: /* b */
            switch (sel) {
                case 0: return (uint8_t)(V_COMB + ch);
                case 1: return (uint8_t)(V_T0 + ch);
                case 2: return (uint8_t)(V_T1 + ch);
                case 3: return (uint8_t)(V_PRIM + ch);
                case 4: return (uint8_t)(V_SHADE + ch);
                case 5: return (uint8_t)(V_ENV + ch);
                default: return V_ZERO;
            }
        case 2: /* c */
            switch (sel) {
                case 0: return (uint8_t)(V_COMB + ch);
                case 1: return (uint8_t)(V_T0 + ch);
                case 2: return (uint8_t)(V_T1 + ch);
                case 3: return (uint8_t)(V_PRIM + ch);
                case 4: return (uint8_t)(V_SHADE + ch);
                case 5: return (uint8_t)(V_ENV + ch);
                case 7: return V_COMB + 3;
                case 8: return V_T0 + 3;
                case 9: return V_T1 + 3;
                case 10: return V_PRIM + 3;
                case 11: return V_SHADE + 3;
                case 12: return V_ENV + 3;
                case 13: return V_LODF;
                case 14: return V_PLODF;
                default: return V_ZERO;
            }
        default: /* d */
            switch (sel) {
                case 0: return (uint8_t)(V_COMB + ch);
                case 1: return (uint8_t)(V_T0 + ch);
                case 2: return (uint8_t)(V_T1 + ch);
                case 3: return (uint8_t)(V_PRIM + ch);
                case 4: return (uint8_t)(V_SHADE + ch);
                case 5: return (uint8_t)(V_ENV + ch);
                case 6: return V_ONE;
                default: return V_ZERO;
            }
    }
}

static uint8_t idx_a(int kind, int sel) {
    if (kind == 2) { /* c alfa */
        switch (sel) {
            case 0: return V_LODF;
            case 1: return V_T0 + 3;
            case 2: return V_T1 + 3;
            case 3: return V_PRIM + 3;
            case 4: return V_SHADE + 3;
            case 5: return V_ENV + 3;
            case 6: return V_PLODF;
            default: return V_ZERO;
        }
    }
    switch (sel) {
        case 0: return V_COMB + 3;
        case 1: return V_T0 + 3;
        case 2: return V_T1 + 3;
        case 3: return V_PRIM + 3;
        case 4: return V_SHADE + 3;
        case 5: return V_ENV + 3;
        case 6: return V_ONE;
        default: return V_ZERO;
    }
}

static int uses_tex(const uint8_t *idx, int n, int lo);
void rg64_decode_combiner(rg64_combiner *comb, uint32_t w0, uint32_t w1) {
    int sa[2], sb[2], sc[2], sd[2], aa[2], ab[2], ac[2], ad[2], ch, k;
    sa[0] = (int)((w0 >> 20) & 15);
    sc[0] = (int)((w0 >> 15) & 31);
    aa[0] = (int)((w0 >> 12) & 7);
    ac[0] = (int)((w0 >> 9) & 7);
    sb[0] = (int)((w1 >> 28) & 15);
    sd[0] = (int)((w1 >> 15) & 7);
    ab[0] = (int)((w1 >> 12) & 7);
    ad[0] = (int)((w1 >> 9) & 7);
    sa[1] = (int)((w0 >> 5) & 15);
    sc[1] = (int)(w0 & 31);
    sb[1] = (int)((w1 >> 24) & 15);
    aa[1] = (int)((w1 >> 21) & 7);
    ac[1] = (int)((w1 >> 18) & 7);
    sd[1] = (int)((w1 >> 6) & 7);
    ab[1] = (int)((w1 >> 3) & 7);
    ad[1] = (int)(w1 & 7);
    for (k = 0; k < 2; k++) {
        for (ch = 0; ch < 3; ch++) {
            comb->cy[k].rgb[ch][0] = idx_rgb(0, sa[k], ch);
            comb->cy[k].rgb[ch][1] = idx_rgb(1, sb[k], ch);
            comb->cy[k].rgb[ch][2] = idx_rgb(2, sc[k], ch);
            comb->cy[k].rgb[ch][3] = idx_rgb(3, sd[k], ch);
        }
        comb->cy[k].a[0] = idx_a(0, aa[k]);
        comb->cy[k].a[1] = idx_a(1, ab[k]);
        comb->cy[k].a[2] = idx_a(2, ac[k]);
        comb->cy[k].a[3] = idx_a(3, ad[k]);
    }
    for (k = 0; k < 2; k++) {
        const CombCycle *c = &comb->cy[k];
        int ch, t;
        for (t = 0; t < 2; t++) {
            int u = uses_tex(c->a, 4, t ? V_T1 : V_T0);
            for (ch = 0; ch < 3; ch++) {
                u |= uses_tex(c->rgb[ch], 4, t ? V_T1 : V_T0);
            }
            comb->useTex[k][t] = u;
        }
    }
}

static int uses_tex(const uint8_t *idx, int n, int lo) {
    int i;
    for (i = 0; i < n; i++) {
        if (idx[i] >= lo && idx[i] < lo + 4) {
            return 1;
        }
    }
    return 0;
}


unsigned rg64_combiner_textures(const rg64_combiner *c, unsigned cycles) {
    if (cycles == 1) return (unsigned)c->useTex[1][0] | ((unsigned)c->useTex[1][1] << 1);
    if (cycles == 2) return (unsigned)c->useTex[0][0] |
        ((unsigned)(c->useTex[0][1] | c->useTex[1][0] | c->useTex[1][1]) << 1);
    return 0;
}

unsigned rg64_material_texture_mask(const rg64_material *m){
    if(!m||(m->cycles!=1&&m->cycles!=2))return 0;
    rg64_combiner c;
    rg64_decode_combiner(&c,m->combine_w0,m->combine_w1);
    return rg64_combiner_textures(&c,m->cycles);
}

/* Same rounding/clamping as Miyoo cc_calc, expressed without implementation-
 * defined negative signed shifts in the C reference. */
static int calc(const uint8_t idx[4], const int v[V_N]) {
    int x = (v[idx[0]] - v[idx[1]]) * v[idx[2]] + 128;
    int r = (x >= 0 ? x / 256 : -((-x + 255) / 256)) + v[idx[3]];
    return r < 0 ? 0 : r > 255 ? 255 : r;
}
static void evaluate_cycle(const CombCycle *c, const int v[V_N], int result[4]) {
    for (int ch=0; ch<3; ++ch) result[ch]=calc(c->rgb[ch],v);
    result[3]=calc(c->a,v);
}
int rg64_combiner_eval(const rg64_material *m, const uint8_t t0[4],
                       const uint8_t t1[4], const uint8_t shade[4], uint8_t out[4]) {
    if (!m || !shade || !out || (m->cycles!=1 && m->cycles!=2)) return 0;
    rg64_combiner c;
    int v[V_N]={0}, result[4];
    rg64_decode_combiner(&c,m->combine_w0,m->combine_w1);
    for (int i=0;i<4;++i) {
        v[V_T0+i]=t0?t0[i]:0; v[V_T1+i]=t1?t1[i]:0;
        v[V_PRIM+i]=m->primitive[i]; v[V_ENV+i]=m->environment[i]; v[V_SHADE+i]=shade[i];
    }
    v[V_LODF]=m->lod_fraction; v[V_PLODF]=m->primitive_lod_fraction;
    v[V_ONE]=255; v[V_NOISE]=128;
    if(m->cycles==2){
        evaluate_cycle(&c.cy[0],v,result);
        for(int i=0;i<4;++i){v[V_COMB+i]=result[i];v[V_T0+i]=v[V_T1+i];}
    }
    evaluate_cycle(&c.cy[1],v,result);
    if(m->fog_blend){
        int fog_a=m->fog_blend==RG64_FOG_COLOR_ALPHA?m->fog_color[3]:
            m->fog_blend==RG64_FOG_COMBINER_ALPHA?result[3]:
            m->fog_blend==RG64_FOG_FULL?255:shade[3];
        for(int i=0;i<3;i++)result[i]=(m->fog_color[i]*fog_a+result[i]*(255-fog_a))/255;
    }
    if(m->opaque_after_alpha_test)result[3]=255;
    for(int i=0;i<4;++i)out[i]=(uint8_t)result[i];
    return 1;
}

typedef struct { char *p; size_t left; int ok; } Source;
static void emit(Source *s, const char *fmt, ...) {
    if(!s->ok)return;
    va_list ap;va_start(ap,fmt);
    int n=vsnprintf(s->p,s->left,fmt,ap);va_end(ap);
    if(n<0||(size_t)n>=s->left){s->ok=0;return;}
    s->p+=n;s->left-=(size_t)n;
}
static const char *value(unsigned idx, int second,int rdp9) {
    if(rdp9&&idx==V_ONE)return "256";
    static const char *const names[V_N]={
        "comb.r","comb.g","comb.b","comb.a",
        "t0.r","t0.g","t0.b","t0.a",
        "t1.r","t1.g","t1.b","t1.a",
        "prim.r","prim.g","prim.b","prim.a",
        "sh.r","sh.g","sh.b","sh.a",
        "envc.r","envc.g","envc.b","envc.a",
        "lod","plod","255","0","128","0","0","0"
    };
    if(second&&idx>=V_T0&&idx<V_T0+4)idx+=4;
    return idx<V_N?names[idx]:"0";
}
static void expression(Source *s,const uint8_t idx[4],int second,int rdp9){
    emit(s,"cc(%s,%s,%s,%s)",value(idx[0],second,rdp9),value(idx[1],second,rdp9),
         value(idx[2],second,rdp9),value(idx[3],second,rdp9));
}
static void cycle(Source *s,const CombCycle *c,int second,const char *target,int rdp9){
    emit(s,"%s=ivec4(",target);
    for(int i=0;i<3;++i){expression(s,c->rgb[i],second,rdp9);emit(s,",");}
    expression(s,c->a,second,rdp9);emit(s,");\n");
}
/* GPU translation of shift_coord, wrap_coord, fetch and gx_tex_sample in
 * the same Miyoo gfx_tri.c donor. Two-cycle texture mapping is independent
 * of this sampling logic. Fetch addresses decoded RGBA8 texels directly.
 * Like GLideN64's Fast three-point filter, select the diagonal anchor
 * before sampling: three texels, not four on the upper half. Preserve
 * Miyoo's fixed-point weights, rounding, wrapping and clamp exactly. */
static void tile_source(Source *s) {
    emit(s,"%s",
        "int wrap_coord(int i,int cm,int mask,int clipw){\n"
        " if((cm&2)!=0)i=clamp(i,0,clipw-1);\n"
        " if(mask!=0){if((cm&1)!=0&&(i&(1<<mask))!=0)i=~i;i&=(1<<mask)-1;}\n"
        " else i=clamp(i,0,clipw-1);return i;}\n"
        "ivec4 fetch_tile(highp sampler2D tex,ivec2 p,ivec4 cm,ivec2 clipwh){\n"
        " ivec2 q=ivec2(wrap_coord(p.x,cm.x,cm.z,clipwh.x),wrap_coord(p.y,cm.y,cm.w,clipwh.y));\n"
        " q=clamp(q,ivec2(0),textureSize(tex,0)-1);\n"
        " return ivec4(floor(texelFetch(tex,q,0)*255.0+0.5));}\n"
        "ivec4 sample_tile(highp sampler2D tex,vec4 transform,ivec4 cm,ivec2 clipwh,bool three){\n"
        " ivec2 st=ivec2(floor(t*transform.xy-transform.zw));\n"
        " ivec2 p=st>>5;if(!three)return fetch_tile(tex,p,cm,clipwh);\n"
        " ivec2 f=st&31;bool upper=f.x+f.y>=32;\n"
        " ivec2 anchor=p+ivec2(upper?1:0);ivec2 w=upper?ivec2(32-f.y,32-f.x):f;\n"
        " ivec4 a=fetch_tile(tex,anchor,cm,clipwh);\n"
        " ivec4 b=fetch_tile(tex,p+ivec2(1,0),cm,clipwh);\n"
        " ivec4 c=fetch_tile(tex,p+ivec2(0,1),cm,clipwh);\n"
        " ivec4 v=a+((w.x*(b-a)+w.y*(c-a)+16)>>5);\n"
        " return clamp(v,ivec4(0),ivec4(255));}\n");
}
static void sample_source(Source *s,unsigned mask,unsigned modes,unsigned i){
    unsigned mode=(modes>>(i*2))&3u;
    if(!(mask&(1u<<i))){emit(s,"ivec4 t%u=ivec4(0);\n",i);return;}
    if(mode==0){emit(s,"ivec4 t%u=ivec4(floor(texture(tex%u,t)*255.0+0.5));\n",i,i);return;}
    emit(s,"ivec4 t%u=sample_tile(tex%u,transform%u,cm%u,clipwh%u,%s);\n",
         i,i,i,i,i,mode==2?"true":"false");
}
int rg64_combiner_fragment_mode(const rg64_combiner *c,unsigned cycles,unsigned modes,int resident_decal,int rdp9,unsigned quantization,int memory_blend,int strict_decal,int coverage_variant,char *out,size_t n){
    if(!c||!out||!n||(cycles!=1&&cycles!=2)||resident_decal<0||resident_decal>RG64_DEPTH_RECEIVER_WRITE||quantization>RG64_COLOR_DITHER_BAYER||(memory_blend&&!quantization)||coverage_variant<0||coverage_variant>2)return 0;
    Source s={out,n,1};
    unsigned mask=rg64_combiner_textures(c,cycles);
    emit(&s,"#version 300 es\nprecision highp float;precision highp int;\n");
    emit(&s,coverage_variant==2?"vec2 t;uniform highp int affine_shade;":
         "in vec2 t;in vec4 shade;uniform highp int affine_shade;");
    emit(&s,(resident_decal==RG64_DEPTH_RECEIVER_WRITE||coverage_variant)?"\nlayout(location=0) out vec4 frag;\n":"out vec4 frag;\n");
    if(coverage_variant)emit(&s,"layout(location=2) out vec4 coverage_out;\n");
    emit(&s,"uniform highp sampler2D tex0;uniform highp sampler2D tex1;\n"
         "uniform vec4 transform0,transform1;uniform ivec4 cm0,cm1;uniform ivec2 clipwh0,clipwh1;\n"
         "uniform ivec4 prim,envc;uniform int lod,plod,alpha_ref,alpha_mode,coverage_alpha,target_height,fog_blend;uniform ivec4 fog_color;uniform int opaque_after_alpha_test;\n"
         );
    if(rdp9)emit(&s,
         "int special9(int x){int u=x&511;return u>=384?u-512:u;}\n"
         "int signed9(int x){int u=x&511;return u>=256?u-512:u;}\n"
         "int cc(int a,int b,int c,int d){return ((((special9(a)-special9(b))*signed9(c)+128)>>8)+special9(d))&511;}\n"
         "int output8(int x){return clamp(special9(x),0,255);}\n");
    else emit(&s,"int cc(int a,int b,int c,int d){return clamp((((a-b)*c+128)>>8)+d,0,255);}\n");
    if(coverage_variant==2){
        emit(&s,"%s",rg64_rdp_declarations);
        if(resident_decal==RG64_DEPTH_RECEIVER_WRITE)emit(&s,"layout(location=1) out vec4 receiver_dz;\n");
    }else{
        if(resident_decal==RG64_DEPTH_RESIDENT||resident_decal==RG64_DEPTH_RECEIVER_DECAL)
            emit(&s,"uniform highp sampler2D resident_z;\n");
        if(resident_decal==RG64_DEPTH_RECEIVER_DECAL)
            emit(&s,"uniform highp sampler2D resident_dz;\n" RG64_RECEIVER_DZ_GLSL);
        if(resident_decal==RG64_DEPTH_RECEIVER_WRITE)
            emit(&s,"layout(location=1) out vec4 receiver_dz;\n" RG64_RECEIVER_DZ_GLSL);
        if(memory_blend)emit(&s,"uniform highp sampler2D memory_color;\n");
    }
    if(modes)tile_source(&s);
    if(coverage_variant==2)emit(&s,"void main(){%s",rg64_rdp_begin);
    else emit(&s,"void main(){ivec4 comb=ivec4(0);ivec4 sh=ivec4(floor(clamp(affine_shade!=0?shade*gl_FragCoord.w:shade,0.0,1.0)*255.0+0.5));\n");
    /* Read Z from a distinct immutable depth snapshot, never the active FBO.
       Compute derivatives before discard. Bounded approximation: no N64 DZ
       or hidden coverage; reject far-clear pixels that have no receiver. */
    if(resident_decal==RG64_DEPTH_RESIDENT)emit(&s,
         "float z=gl_FragCoord.z*262143.0;\n"
         "float tol=min(1023.0,16.0+2.0*(abs(dFdx(z))+abs(dFdy(z))));\n"
         "float rz=texelFetch(resident_z,ivec2(gl_FragCoord.xy),0).r*262143.0;\n"
         "if(rz>=262142.5||abs(z-rz)>tol)discard;\n");
    /* For known receiver metadata, combine independent slope estimates
       after quantizing the stored Z to the N64's variable precision.
       Retain the old safety bound and unknown-metadata fallback. */
    if(resident_decal==RG64_DEPTH_RECEIVER_DECAL)emit(&s,
         "float z=gl_FragCoord.z*262143.0;\n"
         "float tol=min(1023.0,16.0+2.0*(abs(dFdx(z))+abs(dFdy(z))));\n"
         "int incoming=receiver_code(z);ivec2 pixel=ivec2(gl_FragCoord.xy);\n"
         "float rz=texelFetch(resident_z,pixel,0).r*262143.0;\n"
         "int rc=int(floor(texelFetch(resident_dz,pixel,0).r*16.0+0.5));\n"
         "if(rz>=262142.5)discard;\n"
         "if(rc>0&&rc<=16){int sz=int(floor(rz+0.5));\n"
         "int exponent=sz>=260096?7:sz>=258048?6:sz>=253952?5:sz>=245760?4:"
         "sz>=229376?3:sz>=196608?2:sz>=131072?1:0;\n"
         "int step=1<<max(6-exponent,0);rz=float((sz/step)*step);\n"
         "int rd=1<<(rc-1);\n");
    if(resident_decal==RG64_DEPTH_RECEIVER_DECAL){
        if(strict_decal){
            /* Angrylion z_compare DEC: the largest bit of the OR of
             * normalized incoming/receiver DZ; near max DZ is coplanar.
             * Source gradients are still GLES estimates, not N64 setup. */
            emit(&s,"bool coplanar=exponent<3&&rd==32768;\n"
                "if(exponent<3&&!coplanar)rd=max(rd*2,16>>exponent);\n"
                "int iz=int(floor(z+0.5));int mr=int(rz);\n"
                "int dt=8*max(rd,1<<(incoming-1));\n"
                "if(!coplanar&&abs(iz-mr)>dt)discard;}else if(abs(z-rz)>tol)discard;\n");
        }else emit(&s,"if(exponent<3)rd=rd==32768?32768:max(rd*2,16>>exponent);\n"
                "tol=float(min(1023,8*max(rd,1<<(incoming-1))));}\n"
                "if(abs(z-rz)>tol)discard;\n");
    }
    if(resident_decal==RG64_DEPTH_RECEIVER_WRITE&&coverage_variant!=2)
        emit(&s,"int dz_code=receiver_code(gl_FragCoord.z*262143.0);\n");
    sample_source(&s,mask,modes,0);
    sample_source(&s,mask,modes,1);
    if(cycles==2)cycle(&s,&c->cy[0],0,"comb",rdp9);
    cycle(&s,&c->cy[1],cycles==2,"ivec4 result",rdp9);
    if(rdp9)emit(&s,"result=ivec4(output8(result.r),output8(result.g),output8(result.b),output8(result.a));\n");
    if(coverage_variant==2){
        /* Two-cycle alpha compare observes the first cycle; coverage
         * multiplication and final alpha use the second cycle. */
        emit(&s,"int alpha_test_value=alpha_cvg(%s,cv,alpha_dith);\n",
             cycles==2?"output8(comb.a)":"result.a");
        emit(&s,"if((rdp_lo&3u)==1u&&alpha_test_value<alpha_ref)discard;\n%s",rg64_rdp_finish);
        if(cycles==2)emit(&s,"result.rgb=blend_cycle(result,mem,min(255,sh.a+alpha_dith),0,false,blend,wrap,shift);\n");
        emit(&s,"result.rgb=blend_cycle(result,mem,min(255,sh.a+alpha_dith),%u,true,blend,wrap,shift);\n",cycles-1);
        emit(&s,"%s",rg64_rdp_write);
        if(resident_decal==RG64_DEPTH_RECEIVER_WRITE)
            emit(&s,"receiver_dz=vec4(float(rdp_control.w+1)/16.0,0.0,0.0,1.0);\n");
        emit(&s,"}\n");return s.ok;
    }
    emit(&s,"if((alpha_mode==1&&result.a<alpha_ref)||(coverage_alpha!=0&&result.a<32))discard;\n"
         "if(alpha_mode==3){const int b[16]=int[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);\n"
         "int x=int(gl_FragCoord.x)&3;int y=(target_height-1-int(gl_FragCoord.y))&3;\n"
         "if(result.a<b[4*y+x]*16+8)discard;}\n"
         "if(fog_blend!=0){int fa=fog_blend==2?fog_color.a:fog_blend==3?result.a:fog_blend==4?255:sh.a;result.rgb=(fog_color.rgb*fa+result.rgb*(255-fa))/255;}\n"
         "if(opaque_after_alpha_test!=0)result.a=255;\n");
    /* Donor subset: read RGB555 memory, with or without low-bit
     * replication according to the current color-dither policy. Integer
     * source-over divides by 255 and truncates, then the donor writes A1.
     * Fog and alpha rejection have already happened. */
    if(memory_blend){
        emit(&s,"ivec3 mem5=ivec3(floor(texelFetch(memory_color,ivec2(gl_FragCoord.xy),0).rgb*255.0+0.5))>>3;\n");
        emit(&s,quantization>=RG64_COLOR_DITHER_MAGIC?"ivec3 mem8=mem5<<3;\n":"ivec3 mem8=(mem5<<3)|(mem5>>2);\n");
        emit(&s,"result.rgb=(result.rgb*result.a+mem8*(255-result.a))/255;result.a=255;\n");
    }
    /* Expanded RGB555 storage preserves the exact subsequent 16-bit
     * export. Pattern follows the blend, not the incoming color. */
    if(quantization>=RG64_COLOR_DITHER_MAGIC){
        emit(&s,quantization==RG64_COLOR_DITHER_MAGIC?
            "const int cd[16]=int[16](7,1,6,0,3,5,2,4,4,2,5,3,0,6,1,7);\n":
            "const int cd[16]=int[16](7,3,6,2,1,5,0,4,6,2,7,3,0,4,1,5);\n");
        emit(&s,"int cx=int(gl_FragCoord.x)&3;int cy=(target_height-1-int(gl_FragCoord.y))&3;\n"
            "result.rgb=min(result.rgb+ivec3(cd[4*cy+cx]),ivec3(255));\n");
    }
    if(quantization)emit(&s,"ivec3 q=result.rgb>>3;result.rgb=(q<<3)|(q>>2);result.a=result.a>=128?255:0;\n");
    emit(&s,"frag=vec4(result)/255.0;");
    if(coverage_variant==1)emit(&s,"coverage_out=vec4(0.0,0.0,0.0,1.0);");
    if(resident_decal==RG64_DEPTH_RECEIVER_WRITE)
        emit(&s,"\nreceiver_dz=vec4(float(dz_code)/16.0,0.0,0.0,1.0);\n");
    emit(&s,"}\n");
    return s.ok;
}

int rg64_combiner_fragment(const rg64_combiner *c,unsigned cycles,unsigned modes,int resident_decal,char *out,size_t n){
    return rg64_combiner_fragment_mode(c,cycles,modes,resident_decal,0,0,0,0,0,out,n);
}
