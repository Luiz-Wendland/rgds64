#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#define BASE 0x80000000u
#define SIZE 0x10000u
#define VTX (BASE + 0x1000u)
#define OP(x) ((uint32_t)(x) << 24)
#define MOVE_FOG (OP(GX_MOVEWORD) | (GX_MW_FOG << 16))
#define VERTEX_AT(slot, addr) {OP(GX_VTX) | (1u << 12) | (((slot) + 1u) << 1), (addr)}
#define VERTEX(slot) VERTEX_AT(slot, VTX)
#define TRI(a, b, c) {OP(GX_TRI1) | (2u*(a) << 16) | (2u*(b) << 8) | 2u*(c), 0}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "fog ucode:%d: %s\n", __LINE__, #x); goto done; } } while (0)

/* Capture actual interpreter output at the triangle submission boundary.
 * No renderer policy, GL approximation or game assets enter this test. */
static GxVtx emitted[8][3];
static unsigned emit_count;
void __wrap_oot_gpu_tri(const GxVtx *a, const GxVtx *b, const GxVtx *c) {
    if (emit_count < 8) {
        emitted[emit_count][0] = *a;
        emitted[emit_count][1] = *b;
        emitted[emit_count][2] = *c;
    }
    ++emit_count;
}

static int clip_fog(void *ram, int unequal_w) {
    gx_rdp_init();
    gx.mp[0] = gx.mp[10] = gx.mp[15] = 1.0f;
    gx.mp[5] = 0.5f;
    int16_t positions[][3] = {{0, -1, 0}, {4, 0, 0}, {0, 1, 0}, {1, 0, 0}};
    if(unequal_w){
        gx.mp[3]=0.125f; /* Outside vertex x=8, w=2; clip plane x=2*w. */
        positions[1][0]=8;
    }
    for (unsigned i=0;i<4;++i)
        memcpy((void *)(uintptr_t)(VTX+16u*i), positions[i], sizeof positions[i]);
    const GxCmd list[] = {
        {OP(GX_GEOMETRYMODE) | 0xffffffu, GX_G_FOG | GX_G_SHADING_SMOOTH},
        {MOVE_FOG, 0x20u},
        VERTEX_AT(0, VTX), VERTEX_AT(2, VTX+32u),
        {MOVE_FOG, 0xa0u},
        VERTEX_AT(1, VTX+16u), VERTEX_AT(3, VTX+48u),
        {MOVE_FOG, 0xe0u}, /* Existing vertices must not gain this fog. */
        TRI(0, 3, 2), TRI(0, 1, 2), {OP(GX_ENDDL), 0},
    };
    memcpy(ram,list,sizeof list);
    emit_count=0;
    if(gx_run_dl(BASE,NULL)!=0||emit_count!=3||emitted[0][0].a!=32.0f||
       emitted[0][1].a!=160.0f||emitted[0][2].a!=32.0f)return 0;
    unsigned cached=0,intersections=0;
    const float expected_x=unequal_w?8.0f/3.0f:2.0f;
    const float expected_alpha=unequal_w?32.0f+128.0f/3.0f:96.0f;
    for(unsigned t=1;t<emit_count;++t)for(unsigned v=0;v<3;++v){
        const GxVtx *p=&emitted[t][v];
        if(p->x==0.0f&&p->a==32.0f)++cached;
        else if(fabsf(p->x-expected_x)<0.001f&&fabsf(p->a-expected_alpha)<0.001f)++intersections;
        else{
            fprintf(stderr,"clipped fog: x=%g alpha=%g\n",(double)p->x,(double)p->a);
            return 0;
        }
    }
    return cached==3&&intersections==3;
}

int main(void) {
    int rc = 1;
    void *ram = mmap((void *)(uintptr_t)BASE, SIZE, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (ram == MAP_FAILED) { perror("mmap"); return 1; }
    CHECK((uintptr_t)ram == BASE);
    gx_ram_end = BASE + SIZE;
    gx_rdp_init();
    gx_brilho = 0;
    gx.mp[0] = gx.mp[5] = gx.mp[10] = gx.mp[15] = 1.0f;
    ((uint8_t *)(uintptr_t)VTX)[15] = 77;
    /* Fog on zero-Z vertices is the signed offset. Keep the RDP's fog
       color and the previously loaded vertex intact across the switch. */
    const GxCmd list[] = {
        {OP(GX_GEOMETRYMODE) | 0xffffffu, GX_G_FOG},
        {OP(GX_SETFOGCOLOR), 0x486887b2u},
        {MOVE_FOG, 0xffe000a0u},
        VERTEX(0),
        {OP(GX_RDPHALF_1), BASE + 0x2000u},
        {OP(GX_LOAD_UCODE) | 0x7ffu, BASE + 0x2800u},
        VERTEX(1),
        {MOVE_FOG, 0x00c00025u},
        VERTEX(2),
        {OP(GX_GEOMETRYMODE) | (0xffffffu & ~GX_G_FOG), 0},
        VERTEX(3),
        {OP(GX_ENDDL), 0},
    };
    memcpy(ram, list, sizeof list);
    CHECK(gx_run_dl(BASE, NULL) == 0 && gx.ucodeSwitch == 1);
    CHECK(gx.vtx[0].valid && gx.vtx[0].a == 160.0f);
    CHECK(gx.vtx[1].valid && gx.vtx[1].a == 0.0f);
    CHECK(gx.vtx[2].valid && gx.vtx[2].a == 37.0f);
    CHECK(gx.vtx[3].valid && gx.vtx[3].a == 77.0f);
    const uint8_t fog[] = {0x48, 0x68, 0x87, 0xb2};
    CHECK(memcmp(gx.fogc, fog, sizeof fog) == 0);
    CHECK(clip_fog(ram,0));
    CHECK(clip_fog(ram,1));
    rc = 0;
done:
    munmap(ram, SIZE);
    return rc;
}
