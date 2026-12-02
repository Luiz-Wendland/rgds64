#include "rg64_fast3d.h"
#include "combiner.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    rg64_f3d_layout layout;
    const uint32_t shade = (1u << 9) | (1u << 21) | (1u << 24);
    const uint32_t texture = 5u << 9;
    assert(rg64_f3d_probe(shade, &layout) == RG64_F3D_OK);
    assert(layout.stride_floats == 8 && layout.inputs == 1 && !layout.texture_mask);
    const float buffer[24] = {
        -1,1,0,1, 1,0,0,1,
        0,0,0,1, 0,1,0,1,
        1,-1,0,1, 0,0,1,1
    };
    rg64_vertex v[3];
    assert(rg64_f3d_vertices(shade, buffer, 24, 1, v, 3) == RG64_F3D_OK);
    assert(v[0].position[0] == -1.0f && v[0].rgba[0] == 255 && v[2].rgba[2] == 255);
    assert(rg64_f3d_vertices(shade, buffer, 23, 1, v, 3) == RG64_F3D_BAD_ARGUMENT);
    rg64_material mat = {.cycles=1,.combine_w0=layout.combine_w0,.combine_w1=layout.combine_w1};
    uint8_t rgba[4], tex[4] = {3,17,113,147};
    assert(rg64_combiner_eval(&mat, tex, tex, v[0].rgba, rgba));
    assert(memcmp(rgba,v[0].rgba,4)==0);
    assert(rg64_f3d_probe(texture, &layout) == RG64_F3D_OK);
    assert(layout.stride_floats == 6 && layout.texture_mask == 1);
    mat.combine_w0=layout.combine_w0; mat.combine_w1=layout.combine_w1;
    assert(rg64_combiner_eval(&mat, tex, tex, v[0].rgba, rgba));
    assert(memcmp(rgba,tex,3)==0 && rgba[3]==255);
    assert(rg64_f3d_probe(shade | 1u<<25, &layout) == RG64_F3D_FOG);
    assert(layout.stride_floats == 12);
    assert(rg64_f3d_probe(2u<<9, &layout) == RG64_F3D_MULTIPLE_INPUTS);
    assert(rg64_f3d_probe(6u<<9, &layout) == RG64_F3D_MUX);
    puts("Fast3D PC layout and subset combiner checks passed");
    return 0;
}
