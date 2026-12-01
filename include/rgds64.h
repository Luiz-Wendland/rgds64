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
rg64 *rg64_create(int width, int height, char *error, size_t error_size);
void rg64_destroy(rg64 *r);
int rg64_begin(rg64 *r, const float rgba[4]);
/* Returns zero on failure. Textures are owned by the renderer. */
uint32_t rg64_texture_create(rg64 *r, int width, int height, const void *rgba);
void rg64_texture_delete(rg64 *r, uint32_t texture);
int rg64_draw(rg64 *r, const rg64_state *state, const rg64_vertex *vertices, size_t count);
/* Diagnostic only: bottom-left origin, tightly packed RGBA8. */
int rg64_read_rgba(rg64 *r, void *pixels, size_t size);
const char *rg64_gpu_name(rg64 *r);
#ifdef __cplusplus
}
#endif
#endif
