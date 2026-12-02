#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#define BASE 0x80000000u
#define SIZE 0x10000u
#define VTX (BASE + 0x1000u)
#define OP(x) ((uint32_t)(x) << 24)
#define MOVE_FOG (OP(GX_MOVEWORD) | (GX_MW_FOG << 16))
#define VERTEX(slot) {OP(GX_VTX) | (1u << 12) | (((slot) + 1u) << 1), VTX}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "fog ucode:%d: %s\n", __LINE__, #x); goto done; } } while (0)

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
    rc = 0;
done:
    munmap(ram, SIZE);
    return rc;
}
