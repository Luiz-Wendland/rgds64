#include "rg64_fast3d.h"

rg64_f3d_result rg64_f3d_queue(rg64 *r, uint32_t id,
    const rg64_state *state, uint32_t tex1, const float *input,
    size_t len, size_t triangles, rg64_vertex *scratch, size_t capacity)
{
    if (!r || !state)
        return RG64_F3D_BAD_ARGUMENT;
    rg64_f3d_layout layout;
    rg64_f3d_result result = rg64_f3d_probe(id, &layout);
    if (result != RG64_F3D_OK)
        return result;
    if (((layout.texture_mask & 1) && !state->texture) ||
        ((layout.texture_mask & 2) && !tex1))
        return RG64_F3D_BAD_ARGUMENT;
    result = rg64_f3d_vertices(id, input, len, triangles, scratch, capacity);
    if (result != RG64_F3D_OK || !triangles)
        return result;
    rg64_state gl = *state;
    gl.affine_shade = 0; /* original PC Fast3D GLSL uses perspective varyings */
    if (!(layout.texture_mask & 1))
        gl.texture = 0;
    rg64_material material = {
        .combine_w0=layout.combine_w0,.combine_w1=layout.combine_w1,.cycles=1,
        .texture1=(layout.texture_mask & 2) ? tex1 : 0,
    };
    /* Stock PC Fast3D texture edge discards at alpha <= 0.3 and
       makes surviving fragments opaque. This cutoff is on RGDS64's
       quantized combiner result, not an equivalence proof at edges. */
    if (layout.alpha && (layout.shader_id & (1u << 26))) {
        material.alpha_compare = 1; /* threshold, then force surviving alpha */
        material.alpha_threshold = 77;
        material.opaque_after_alpha_test = 1;
    }
    return rg64_submit_material(r, &gl, &material, scratch, triangles * 3)
        ? RG64_F3D_OK : RG64_F3D_RENDERER;
}

rg64_f3d_result rg64_f3d_frame_queue(rg64_frame *frame,uint32_t shader_id,
    const rg64_state *state,uint32_t tex1,const float *input,
    size_t float_count,size_t triangles,rg64_vertex *scratch,size_t capacity)
{
    if(!frame||frame->active!=RG64_FRAME_DRAWING)return RG64_F3D_BAD_ARGUMENT;
    return rg64_f3d_queue(frame->renderer,shader_id,state,tex1,input,float_count,triangles,scratch,capacity);
}
