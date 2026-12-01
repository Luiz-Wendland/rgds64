#ifndef RGDS64_H
#define RGDS64_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Single owner thread. Clip coordinates use GL's -w..w depth range.
 * UV is normalized, color is RGBA8. Texture rows follow GL's upload order. */
typedef struct rg64 rg64;
typedef struct {
    float position[4];
    float uv[2];
    uint8_t rgba[4];
} rg64_vertex;
typedef struct {
    uint32_t depth_test, depth_write, blend, texture;
} rg64_state;

/* Tile mode 0 uses the original normalized UV API; 1 and 2 use raw N64
 * S10.5 coordinates in vertex.uv, independently shifted/scrolled per tile.
 * Mode 1 = point; mode 2 = the Miyoo three-point filter. cm: bit 0 mirror,
 * bit 1 clamp. mask and shift are N64 4-bit fields; ul is 10.2.
 * clip_width/height are the useful texture dimensions (not padded storage).
 * All enabled tiles in a draw must use the same raw coordinate convention. */
enum { RG64_UV_NORMALIZED = 0, RG64_TILE_POINT = 1, RG64_TILE_THREE_POINT = 2 };
typedef struct {
    uint8_t mode, cms, cmt, masks, maskt, shifts, shiftt;
    uint16_t uls, ult, clip_width, clip_height;
} rg64_tile;

/* N64 combiner state. cycles must be 1 or 2. Missing textures are transparent
 * black, matching the Miyoo reference. Each tile has its own addressing state.
 * Alpha compare implements threshold mode; coverage_times_alpha implements
 * the reference's low-alpha rejection, not full RDP coverage. */
typedef struct {
    uint32_t combine_w0, combine_w1, cycles, texture1;
    uint8_t primitive[4], environment[4];
    uint8_t lod_fraction, primitive_lod_fraction;
    uint8_t alpha_compare, alpha_threshold, coverage_times_alpha;
    rg64_tile tile[2];
} rg64_material;
rg64 *rg64_create(int width, int height, char *error, size_t error_size);
void rg64_destroy(rg64 *r);
int rg64_begin(rg64 *r, const float rgba[4]);
/* Scissor in top-left pixel coordinates of the current target. Zero-sized
 * rectangles reject all fragments. Begin resets scissor to full target. */
int rg64_scissor(rg64 *r, int x, int y, int width, int height);
/* Returns zero on failure. Textures are owned by the renderer. */
uint32_t rg64_texture_create(rg64 *r, int width, int height, const void *rgba);
void rg64_texture_delete(rg64 *r, uint32_t texture);
int rg64_draw(rg64 *r, const rg64_state *state, const rg64_vertex *vertices, size_t count);
int rg64_draw_material(rg64 *r, const rg64_state *state, const rg64_material *material,
                       const rg64_vertex *vertices, size_t count);
/* Diagnostic only: bottom-left origin, tightly packed RGBA8. */
int rg64_read_rgba(rg64 *r, void *pixels, size_t size);
const char *rg64_gpu_name(rg64 *r);
#ifdef __cplusplus
}
#endif
#endif
