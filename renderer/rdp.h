#ifndef RG64_RDP_H
#define RG64_RDP_H
#include "rgds64.h"
/* Experimental projected-triangle reference. No native guest addresses
 * or public ABI changes. Screen coordinates are top-left pixel units. */
typedef struct {
    float position[12]; /* x, y, Z18, reciprocal W; three vec4 */
    float uv[6],rgba[12];
    uint32_t other_h,other_l;
    uint8_t blend_color[4];
    int depth_compare,depth_write,affine,dz_exp;
} Rg64RdpPrimitive;
/* 0 = invalid/unsupported; 1 = valid; 2 = degenerate (no work).
 * Only positive-W projected triangles, finite screen coordinates,
 * deterministic dither/alpha modes; never guesses unsupported noise. */
int rg64_rdp_setup(Rg64RdpPrimitive *p,int width,int height,const rg64_state *s,
                   const rg64_vertex v[3],uint32_t high,uint32_t low,const uint8_t blend[4]);
/* All 32768 entries independently checked against paraLLEl-RDP
 * 1cecd04 parallel-rdp/luts.hpp, blender_lut. */
void rg64_rdp_divider(uint8_t out[32768]);
#endif
