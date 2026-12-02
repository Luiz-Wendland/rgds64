#ifndef RG64_RDP_SHADER_H
#define RG64_RDP_SHADER_H
/* Original GLES implementation from the documented RDP arithmetic.
 * References: paraLLEl-RDP 1cecd04 (MIT), coverage.h, interpolation.h,
 * depth_test.h, blender.h, memory_interfacing.h, dither.h; independently
 * checked against Angrylion 9c8b9ed zbuffer/coverage/combiner/blender.
 * Only the projected edge and attribute setup, missing noise state and
 * imported hidden bits remain approximations in this diagnostic path. */
static const char rg64_rdp_declarations[] =
    "uniform vec4 rdp_pos[3];uniform vec2 rdp_uv[3];uniform vec4 rdp_rgba[3];\n"
    "uniform highp uint rdp_hi,rdp_lo;uniform ivec4 rdp_control,rdp_blend_color;\n"
    "uniform highp sampler2D resident_z,resident_dz,memory_color,memory_coverage,divider_lut;\n"
    "bool flag(uint bit){return (rdp_lo&bit)!=0u;}\n"
    "float cross2(vec2 a,vec2 b){return a.x*b.y-a.y*b.x;}\n"
    "vec3 bary(vec2 p){vec2 a=rdp_pos[0].xy,b=rdp_pos[1].xy-a,c=rdp_pos[2].xy-a;\n"
    "float area=cross2(b,c);float j=cross2(p-a,c)/area,k=cross2(b,p-a)/area;return vec3(1.0-j-k,j,k);}\n"
    /* Half-open ideal screen spans, evaluated at the RDP's actual
     * staggered sample positions. Use a bounding quad so pixels outside
     * the GLES center-sample triangle can still have nonzero coverage. */
    "int coverage_mask(vec2 p){int mask=0;for(int row=0;row<4;row++){\n"
    "float y=p.y+float(row)*0.25,lo=1e20,hi=-1e20;int edges=0;\n"
    "for(int i=0;i<3;i++){vec2 a=rdp_pos[i].xy,b=rdp_pos[(i+1)%3].xy;\n"
    "if(a.y>b.y){vec2 tmp=a;a=b;b=tmp;}if(y>=a.y&&y<b.y){\n"
    "float x=a.x+(b.x-a.x)*((y-a.y)/(b.y-a.y));lo=min(lo,x);hi=max(hi,x);edges++;}}\n"
    "if(edges<2)continue;float x=p.x+float(row&1)*0.25;\n"
    "if(x>=lo&&x<hi)mask|=1<<(2*row);x+=0.5;if(x>=lo&&x<hi)mask|=2<<(2*row);}return mask;}\n"
    "int z_exp(int z){return z>=260096?7:z>=258048?6:z>=253952?5:z>=245760?4:z>=229376?3:z>=196608?2:z>=131072?1:0;}\n"
    "int topbit(int n){int e=0;for(int i=0;i<15;i++){if(n<2)break;n>>=1;e++;}return e;}\n"
    "int alpha_cvg(int a,int cv,int ad){int a9=a+(a==255?1:0);int prod=(a9*cv+4)>>3;\n"
    "return min(255,flag(8192u)?(flag(4096u)?prod:cv<<5):a9+ad);}\n"
    "int matrix_value(int mode,ivec2 p){const int m[16]=int[16](0,6,1,7,4,2,5,3,3,5,2,4,7,1,6,0);\n"
    "const int b[16]=int[16](0,4,1,5,4,0,5,1,3,7,2,6,7,3,6,2);int i=(p.y&3)*4+(p.x&3);return mode==0?m[i]:b[i];}\n"
    "bool depth_pass(int z,int memcv,ivec2 px,inout int cv,out bool blend,out bool wrap,out ivec2 shift){\n"
    "bool force=flag(16384u),aa=flag(8u);wrap=cv+memcv>=8;int de=rdp_control.w;\n"
    "if(rdp_control.x==0){blend=force||(!wrap&&aa);shift=ivec2(0,min(15-de,4));return true;}\n"
    "int mz=int(floor(texelFetch(resident_z,px,0).r*262143.0+0.5));int exp=z_exp(mz);\n"
    "int step=1<<max(6-exp,0);mz=(mz/step)*step;\n"
    "int code=int(floor(texelFetch(resident_dz,px,0).r*16.0+0.5));int me=clamp(code-1,0,15);\n"
    "shift=clamp(ivec2(de-me,me-de),ivec2(0),ivec2(4));int md=1<<me;\n"
    "bool coplanar=exp<3&&md==32768;if(exp<3)md=coplanar?65535:max(md*2,16>>exp);\n"
    "int comb=topbit((1<<de)|md),window=8*(1<<comb);\n"
    "bool farther=coplanar||z+window>=mz,nearer=coplanar||z-window<=mz;\n"
    "bool front=z<mz,far=mz==262143;blend=force||(!wrap&&aa&&farther);\n"
    "uint mode=(rdp_lo>>10u)&3u;if(mode==3u)return !far&&nearer&&farther;\n"
    "if(mode==2u)return front||far;if(mode==1u&&front&&farther&&wrap){\n"
    "cv=min(8,((((mz>>comb)-(z>>comb))&15)*cv)>>3);return true;}return far||(wrap?front:nearer);}\n"
    "int store_coverage(int cv,int mem,bool blend){uint dest=(rdp_lo>>8u)&3u;\n"
    "if(dest==1u)return (cv+mem)&7;if(dest==2u)return 7;if(dest==3u)return mem;\n"
    "return blend?min(7,cv+mem):(cv-1)&7;}\n"
    "ivec3 pick_color(int sel,ivec4 pixel,ivec4 mem){return sel==0?pixel.rgb:sel==1?mem.rgb:sel==2?rdp_blend_color.rgb:fog_color.rgb;}\n"
    "int divide_channel(int d,int n){return int(floor(texelFetch(divider_lut,ivec2(n&2047,d),0).r*255.0+0.5));}\n"
    "ivec3 blend_cycle(ivec4 pixel,ivec4 mem,int shade_a,int cycle,bool last,bool enable,bool wrap,ivec2 shift){\n"
    "uint off=uint(2*cycle);int p=int((rdp_lo>>(30u-off))&3u),a=int((rdp_lo>>(26u-off))&3u);\n"
    "int m=int((rdp_lo>>(22u-off))&3u),b=int((rdp_lo>>(18u-off))&3u);\n"
    "ivec3 c0=pick_color(p,pixel,mem),c1=pick_color(m,pixel,mem);\n"
    "if(last&&flag(128u)&&!wrap)return c1;\n"
    "if(last&&(!enable||(a==0&&b==0&&pixel.a==255)))return c0;\n"
    "int a0=a==0?pixel.a:a==1?fog_color.a:a==2?shade_a:0;\n"
    "int a1=b==0?255-a0:b==1?mem.a:b==2?255:0;a0>>=3;a1>>=3;\n"
    "if(b==1){a0=(a0>>shift.x)&60;a1=(a1>>shift.y)|3;}\n"
    "ivec3 accum=c0*a0+c1*(a1+1);if(!last||flag(16384u))return (accum>>5)&255;\n"
    "int d=(a0>>2)+(a1>>2)+1;accum>>=2;\n"
    "return ivec3(divide_channel(d,accum.r),divide_channel(d,accum.g),divide_channel(d,accum.b));}\n";

static const char rg64_rdp_begin[] =
    "ivec2 rdp_pixel=ivec2(gl_FragCoord.xy);ivec2 rdp_xy=ivec2(rdp_pixel.x,target_height-1-rdp_pixel.y);\n"
    "vec2 anchor=vec2(rdp_xy);int mask=coverage_mask(anchor),cv=0,first=-1;\n"
    "if(mask==0||(!flag(8u)&&(mask&1)==0))discard;\n"
    "for(int i=0;i<8;i++)if((mask&(1<<i))!=0){if(first<0)first=i;cv++;}\n"
    "int row=first>>1;vec2 sample_at=anchor+vec2(float((first&1)*2+(row&1)),float(row))*0.25;\n"
    "vec3 qv=vec3(rdp_pos[0].w,rdp_pos[1].w,rdp_pos[2].w);\n"
    "vec3 bw=bary(anchor)*qv;float q=bw.x+bw.y+bw.z;if(q<=0.0)discard;bw/=q;\n"
    "t=rdp_uv[0]*bw.x+rdp_uv[1]*bw.y+rdp_uv[2]*bw.z;\n"
    "vec3 w=bary(sample_at);int z=clamp(int(floor(dot(w,vec3(rdp_pos[0].z,rdp_pos[1].z,rdp_pos[2].z))+0.5)),0,262143);\n"
    "vec3 cw=w;if(rdp_control.z==0){cw*=qv;float sq=cw.x+cw.y+cw.z;if(sq<=0.0)discard;cw/=sq;}\n"
    "ivec4 sh=ivec4(floor(clamp(rdp_rgba[0]*cw.x+rdp_rgba[1]*cw.y+rdp_rgba[2]*cw.z,0.0,255.0)+0.5));\n"
    "int cd=int((rdp_hi>>6u)&3u),ad=int((rdp_hi>>4u)&3u),dv=matrix_value(cd&1,rdp_xy);\n"
    "int alpha_dith=ad==3?0:ad==1?7-dv:dv;ivec4 comb=ivec4(0);\n";

static const char rg64_rdp_finish[] =
    "int alpha_before=result.a+(result.a==255?1:0);int product=(alpha_before*cv+4)>>3;\n"
    "result.a=alpha_cvg(result.a,cv,alpha_dith);if(flag(4096u))cv=product>>5;\n"
    "if(flag(8u)&&cv==0)discard;\n"
    "vec4 raw=texelFetch(memory_color,rdp_pixel,0);\n"
    "int code=int(floor(texelFetch(memory_coverage,rdp_pixel,0).r*16.0+0.5));\n"
    /* On CPU import the visible A1 bit survives; the missing hidden bits
     * use the same default as a fill word (0 or 7), never stale metadata. */
    "int memcv=flag(64u)?(code>0?clamp(code-1,0,7):(raw.a>=0.5?7:0)):7;\n"
    "ivec4 mem=ivec4(ivec3(floor(raw.rgb*255.0+0.5))&248,memcv<<5);\n"
    "bool blend,wrap;ivec2 shift;if(!depth_pass(z,memcv,rdp_pixel,cv,blend,wrap,shift)||(flag(8u)&&cv==0))discard;\n";
static const char rg64_rdp_write[] =
    "if(cd<2){for(int i=0;i<3;i++)if((result[i]&7)>dv)result[i]=min(255,(result[i]&248)+8);}\n"
    "int finalcv=store_coverage(cv,memcv,blend);ivec3 q5=result.rgb>>3;\n"
    "frag=vec4(vec3((q5<<3)|(q5>>2))/255.0,(finalcv&4)!=0?1.0:0.0);\n"
    "coverage_out=vec4(float(finalcv+1)/16.0,0.0,0.0,1.0);gl_FragDepth=float(z)/262143.0;\n";
#endif
