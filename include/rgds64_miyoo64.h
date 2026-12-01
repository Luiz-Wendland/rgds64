#ifndef RGDS64_MIYOO64_H
#define RGDS64_MIYOO64_H
#include "rgds64.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Initial adapter boundary for the audited SM64/MK64 handheld SoftVtx:
 * native little-endian IEEE float32 u,v; RGBA8; float32 x,y,z,invw.
 * x/y are top-left target pixels, z is normalized 0..1, UV normalized.
 * len is BYTES, not float count. No PSP view-space or other layouts.
 * Caller supplies reusable output storage (3 vertices per triangle).
 * Converts the entire batch before submission; no heap or GL calls.
 * Set rg64_state.affine_shade=1 on every converted draw. Output storage
 * may be partially written on error; do not submit failed conversions.
 * Other backend state (fog, decal, samplers, combiner) is NOT translated.
 * A successful conversion is not a claim of complete draw equivalence. */
enum { RG64_HH_VERTEX_BYTES = 28 };
typedef enum {
    RG64_HH_OK = 0,
    RG64_HH_BAD_ARGUMENT,
    RG64_HH_BAD_VERTEX
} rg64_hh_result;
rg64_hh_result rg64_hh_convert(const void *bytes, size_t len, size_t triangles,
    int target_width, int target_height, int textured,
    rg64_vertex *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
