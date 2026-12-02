#include "rdp.h"
#include <math.h>
#include <string.h>

int rg64_rdp_setup(Rg64RdpPrimitive *p,int width,int height,const rg64_state *s,
                   const rg64_vertex v[3],uint32_t high,uint32_t low,const uint8_t blend[4]){
    if(!p||!s||!v||!blend||width<=0||height<=0||
       ((high>>6)&3u)==2||((high>>4)&3u)==2||(low&3u)>=2)return 0;
    memset(p,0,sizeof *p);p->other_h=high;p->other_l=low;
    memcpy(p->blend_color,blend,4);
    p->depth_compare=!!s->depth_test;p->depth_write=!!s->depth_write;p->affine=!!s->affine_shade;
    for(unsigned i=0;i<3;i++){
        double w=v[i].position[3];
        if(!isfinite(w)||w<=0||!isfinite(v[i].uv[0])||!isfinite(v[i].uv[1]))return 0;
        double x=((double)v[i].position[0]/w+1)*width*.5;
        double y=(1-(double)v[i].position[1]/w)*height*.5;
        double z=((double)v[i].position[2]/w+1)*.5;
        double q=1./w;
        if(!isfinite(x)||!isfinite(y)||!isfinite(z)||fabs(x)>32768||fabs(y)>32768||
           z<0||z>1||!isfinite(q)||q<1e-12||q>1e12)return 0;
        /* This is a quarter-pixel GBI approximation, not the raw RDP
         * fixed-point edge command or its attribute gradient setup. */
        p->position[4*i]=(float)(floor(x*4+.5)*.25);
        p->position[4*i+1]=(float)(floor(y*4+.5)*.25);
        p->position[4*i+2]=(float)(z*262143.);
        p->position[4*i+3]=(float)q;
        memcpy(p->uv+2*i,v[i].uv,sizeof v[i].uv);
        for(unsigned j=0;j<4;j++)p->rgba[4*i+j]=v[i].rgba[j];
    }
    double x1=p->position[4]-p->position[0],x2=p->position[8]-p->position[0];
    double y1=p->position[5]-p->position[1],y2=p->position[9]-p->position[1];
    double z1=p->position[6]-p->position[2],z2=p->position[10]-p->position[2];
    double area=x1*y2-x2*y1;
    if(area==0)return 2;
    double slope=fabs((z1*y2-z2*y1)/area)+fabs((x1*z2-x2*z1)/area);
    unsigned dz=1;
    while(dz<slope&&p->dz_exp<15){dz*=2;p->dz_exp++;}
    return 1;
}
/* Eight-bit non-restoring RDP divider, represented as a small recurrence
 * rather than importing a precomputed table. 3-bit residual, 4-bit
 * divisor, carry selects add/subtract, output consists of eight carries.
 * Reference data: paraLLEl-RDP (MIT), 1cecd04, luts.hpp. */
void rg64_rdp_divider(uint8_t out[32768]){
    for(unsigned d=0;d<16;d++)for(unsigned n=0;n<2048;n++){
        unsigned rem=((n>>8)+16-d)&7u,carry=0,value=0;
        for(int bit=7;bit>=0;bit--){
            unsigned acc=2*rem+((n>>bit)&1u)+(carry?16-d:d);
            carry=(acc>>4)&1u;rem=acc&7u;value=2*value+carry;
        }
        out[2048*d+n]=(uint8_t)value;
    }
}
