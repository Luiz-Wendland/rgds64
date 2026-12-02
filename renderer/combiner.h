#ifndef RG64_COMBINER_H
#define RG64_COMBINER_H
#include "rgds64.h"
enum {
    V_COMB = 0, V_T0 = 4, V_T1 = 8, V_PRIM = 12, V_SHADE = 16, V_ENV = 20,
    V_LODF = 24, V_PLODF = 25, V_ONE = 26, V_ZERO = 27, V_NOISE = 28, V_N = 32
};
typedef struct {
    uint8_t rgb[3][4];
    uint8_t a[4];
} CombCycle;
typedef struct {
    CombCycle cy[2];
    int useTex[2][2];
} rg64_combiner;
void rg64_decode_combiner(rg64_combiner *comb, uint32_t w0, uint32_t w1);
unsigned rg64_combiner_textures(const rg64_combiner *comb, unsigned cycles);
/* Internal shader variants. The legacy resident mode remains value 1.
 * These values are not public material or renderer ABI fields. */
enum {
    RG64_DEPTH_ORDINARY=0, RG64_DEPTH_RESIDENT=1,
    RG64_DEPTH_RECEIVER_DECAL=2, RG64_DEPTH_RECEIVER_WRITE=3
};
/* Encode ceil(log2(max(1, |dZ/dx|+|dZ/dy|))) + 1 in [1,16].
 * Zero denotes unknown metadata. This is a GLES screen-space estimate
 * in Z18 units, not the RDP's fixed-point primitive setup. Use integer
 * thresholds rather than log2 to make powers of two deterministic. */
#define RG64_RECEIVER_DZ_GLSL \
    "int receiver_code(float z){int n=int(clamp(ceil(abs(dFdx(z))+abs(dFdy(z))),1.0,32768.0))-1;" \
    "int e=0;if(n>=256){n>>=8;e+=8;}if(n>=16){n>>=4;e+=4;}" \
    "if(n>=4){n>>=2;e+=2;}if(n>=2){n>>=1;e+=1;}return e+(n!=0?2:1);}\n"
int rg64_combiner_fragment(const rg64_combiner *comb, unsigned cycles, unsigned tile_modes, int resident_decal, char *out, size_t n);
/* Candidate RDP signed-9 arithmetic. Selector decoding, texture sampling,
 * alpha coverage and blending remain the existing supported subset. */
int rg64_combiner_fragment_mode(const rg64_combiner *comb,unsigned cycles,unsigned tile_modes,
    int resident_decal,int rdp9,unsigned quantization,int memory_blend,int strict_decal,int coverage_variant,char *out,size_t n);
int rg64_combiner_eval(const rg64_material *m, const uint8_t t0[4],
                       const uint8_t t1[4], const uint8_t shade[4], uint8_t out[4]);
#endif
