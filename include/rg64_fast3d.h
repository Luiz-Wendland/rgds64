#ifndef RG64_FAST3D_H
#define RG64_FAST3D_H

#include "rgds64.h"
#include "rg64_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

/* PC Fast3D's shader ID and float VBO, not Miyoo's packed handheld ABI.
 * The probe always reports the wire layout for valid IDs, including IDs
 * outside the supported rendering subset. */
typedef enum {
    RG64_F3D_OK = 0,
    RG64_F3D_BAD_ARGUMENT,
    RG64_F3D_FOG,
    RG64_F3D_EDGE,
    RG64_F3D_NOISE,
    RG64_F3D_MULTIPLE_INPUTS,
    RG64_F3D_MUX,
    RG64_F3D_BAD_VERTEX,
    RG64_F3D_RENDERER
} rg64_f3d_result;

typedef struct {
    uint32_t shader_id;
    uint32_t combine_w0, combine_w1;
    unsigned stride_floats, inputs, texture_mask, alpha;
} rg64_f3d_layout;

rg64_f3d_result rg64_f3d_probe(uint32_t shader_id, rg64_f3d_layout *out);

/* Convert only a supported layout; validation precedes any submission.
 * Input length is a float count; position is already GL clip space.
 * A single varying color is carried through RGBA8, with quantization.
 * The integer combiner differs from the donor's floating-point arithmetic;
 * supported here means translatable, not pixel-identical or gameplay-ready.
 * Sampler/depth/decal, viewport/scissor and render-target ownership must
 * be handled by the caller. Never treat an unsupported batch as success. */
rg64_f3d_result rg64_f3d_vertices(uint32_t shader_id, const float *input,
    size_t float_count, size_t triangles, rg64_vertex *out, size_t capacity);
const char *rg64_f3d_reason(rg64_f3d_result result);

/* Queue a supported translated batch into the current RGDS64 target.
 * Textures must use normalized UV and the RGDS64 default point/clamp
 * sampler. The caller gates out other sampling/decal/viewport behavior.
 * texture is slot 0; tex1 is slot 1. No implicit readback or presentation.
 * A failed status must leave backend selection with the caller; do not
 * try to interleave a donor and RGDS64 within the same render target. */
rg64_f3d_result rg64_f3d_queue(rg64 *r, uint32_t shader_id,
    const rg64_state *state, uint32_t tex1, const float *input,
    size_t float_count, size_t triangles, rg64_vertex *scratch, size_t capacity);
rg64_f3d_result rg64_f3d_frame_queue(rg64_frame *frame,uint32_t shader_id,
    const rg64_state *state,uint32_t tex1,const float *input,
    size_t float_count,size_t triangles,rg64_vertex *scratch,size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
