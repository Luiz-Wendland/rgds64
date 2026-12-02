#ifndef RGDS64_MIYOO64_FRAME_H
#define RGDS64_MIYOO64_FRAME_H

#include "rgds64_miyoo64.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A single resident color/depth pair for the SM64 handheld frontend.
 * A caller owns the renderer and its EGL context throughout this lifetime.
 * Zero-init before opening; close before destroying the renderer/context.
 * Dimensions are render dimensions, not physical panel dimensions.
 * These calls are not an implementation of the donor GfxRenderingAPI. */
typedef struct {
    rg64 *renderer;
    uint32_t color, depth;
    int width, height;
    int active;
} rg64_hh_frame;

int rg64_hh_frame_open(rg64_hh_frame *f, rg64 *renderer, int width, int height);
void rg64_hh_frame_close(rg64_hh_frame *f);
int rg64_hh_frame_begin(rg64_hh_frame *f, const float rgba[4]);
/* Scissor is in full-target coordinates, origin at upper left. Signed
 * origins and rectangles larger than the target are clipped; entirely
 * outside means an empty scissor rather than failed submission. */
int rg64_hh_clip_scissor(int target_width, int target_height,
    int x, int y, int width, int height, int out[4]);
int rg64_hh_frame_scissor(rg64_hh_frame *f, int x, int y, int width, int height);
int rg64_hh_frame_draw(rg64_hh_frame *f, const rg64_state *state,
    const rg64_material *material, const void *source, size_t bytes,
    size_t triangles, rg64_vertex *scratch, size_t scratch_capacity);
/* Finish by flushing. Headless callers may inspect the resident target
 * afterward; windowed callers may then queue the optional GPU blit,
 * followed by their own platform swap. No implicit readback. */
int rg64_hh_frame_end(rg64_hh_frame *f);
int rg64_hh_frame_blit(rg64_hh_frame *f, int x, int y, int width, int height,
    int linear);

#ifdef __cplusplus
}
#endif
#endif
