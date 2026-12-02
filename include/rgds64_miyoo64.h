#ifndef RGDS64_MIYOO64_H
#define RGDS64_MIYOO64_H
#include "rgds64.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Initial adapter boundary for the audited Miyoo64-family handheld SoftVtx:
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

/* Handheld upload types verified in pinned SM64 and MK64 donors.
 * 5551 is little-endian A1B5G5R5, NOT big-endian N64 RGBA5551.
 * 8888 is RGBA bytes. Rows are tightly packed; no reswizzle or flip.
 * For 5551 provide nonoverlapping reusable RGBA8 scratch (4 bytes/texel);
 * for 8888 scratch is unused. Source length must be exact.
 * *texture is zero to create, or an existing same-sized texture to update.
 * The caller owns the texture ID. This helper never deletes it.
 * Returns zero for bad inputs, unsupported formats or renderer failure. */
enum { RG64_HH_PSM_5551 = 1, RG64_HH_PSM_8888 = 3,
       RG64_MK64_PSM_5551 = RG64_HH_PSM_5551, RG64_MK64_PSM_8888 = RG64_HH_PSM_8888 };
int rg64_hh_upload(rg64 *r, uint32_t *texture, unsigned format,
    const void *source, size_t len, int width, int height,
    uint8_t *scratch, size_t scratch_len);
/* Compatibility name from the first experimental MK64-only commit. */
int rg64_hh_mk64_upload(rg64 *r, uint32_t *texture, unsigned format,
    const void *source, size_t len, int width, int height,
    uint8_t *scratch, size_t scratch_len);

/* Convert the audited handheld packed vertices and queue a normalized-UV
 * draw using the caller's explicit RGDS64 state. Material, if supplied,
 * must use normalized UV on both tiles. Preserves the caller's state and
 * enables affine RGBA on the submitted copy. This is not shader-ID,
 * viewport, sampler, blend-mode or combiner translation. Returns zero
 * if conversion or submission fails. Scratch is in vertices, not bytes. */
int rg64_hh_submit_packed(rg64 *r, const rg64_state *state,
    const rg64_material *material, const void *source, size_t len,
    size_t triangles, int width, int height, rg64_vertex *scratch,
    size_t scratch_capacity);

/* Stable game-side texture slots, owned by a single adapter/context.
 * Slot 0 means no texture. A fresh slot has no GPU image until upload.
 * The caller may reset all slots only after clearing its donor texture cache.
 * Do not retain a resolved GPU ID across a size-changing upload. */
typedef struct rg64_hh_textures rg64_hh_textures;
rg64_hh_textures *rg64_hh_textures_create(rg64 *r, uint32_t capacity);
void rg64_hh_textures_destroy(rg64_hh_textures *bank);
uint32_t rg64_hh_texture_slot(rg64_hh_textures *bank);
uint32_t rg64_hh_texture_resolve(const rg64_hh_textures *bank, uint32_t slot);
/* Sampling travels with the donor slot when its GPU image is recreated.
 * Only normalized UV uses this policy; the caller resolves baked mirror
 * and other donor-specific addressing before selecting these modes. */
int rg64_hh_texture_sampling(rg64_hh_textures *bank, uint32_t slot,
    int linear, unsigned wrap_s, unsigned wrap_t);
int rg64_hh_texture_store(rg64_hh_textures *bank, uint32_t slot, unsigned format,
    const void *source, size_t len, int width, int height,
    uint8_t *scratch, size_t scratch_len);
#ifdef __cplusplus
}
#endif
#endif
