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
int rg64_combiner_fragment(const rg64_combiner *comb, unsigned cycles, unsigned tile_modes, int resident_decal, char *out, size_t n);
int rg64_combiner_eval(const rg64_material *m, const uint8_t t0[4],
                       const uint8_t t1[4], const uint8_t shade[4], uint8_t out[4]);
#endif
