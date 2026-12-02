#include "rg64_fast3d.h"
#include <math.h>
#include <string.h>

enum { F3D_ALPHA = 1u << 24, F3D_FOG = 1u << 25,
       F3D_EDGE = 1u << 26, F3D_NOISE = 1u << 27 };

static unsigned selector(uint32_t id, unsigned plane, unsigned slot)
{
    return (id >> (plane * 12 + slot * 3)) & 7u;
}

static int map_selector(unsigned v, unsigned plane, unsigned slot)
{
    static const unsigned rgb_zero[] = {15, 15, 31, 7};
    switch (v) {
    case 0: return plane ? 7 : (int)rgb_zero[slot];
    case 1: return 4; /* carry the one Fast3D input as N64 shade */
    case 5: return 1; /* texel 0 */
    case 6: return plane ? 1 : slot == 2 ? 8 : -1;
    case 7: return 2; /* texel 1 */
    default: return -1;
    }
}

rg64_f3d_result rg64_f3d_probe(uint32_t id, rg64_f3d_layout *out)
{
    if (!out || (id & 0xf0000000u))
        return RG64_F3D_BAD_ARGUMENT;
    *out = (rg64_f3d_layout){.shader_id=id,.alpha=(id & F3D_ALPHA) != 0};
    for (unsigned p = 0; p < 2; ++p)
        for (unsigned q = 0; q < 4; ++q) {
            unsigned v = selector(id, p, q);
            if (v >= 1 && v <= 4 && v > out->inputs)
                out->inputs = v;
            if (v == 5 || v == 6)
                out->texture_mask |= 1;
            if (v == 7)
                out->texture_mask |= 2;
        }
    out->stride_floats = 4 + (out->texture_mask ? 2 : 0)
        + ((id & F3D_FOG) ? 4 : 0) + out->inputs * (3 + out->alpha);
    if (id & F3D_FOG) return RG64_F3D_FOG;
    if (id & F3D_NOISE) return RG64_F3D_NOISE;
    if (out->inputs > 1) return RG64_F3D_MULTIPLE_INPUTS;

    unsigned m[2][4];
    for (unsigned p = 0; p < 2; ++p) {
        unsigned single = selector(id, p, 2) == 0;
        for (unsigned q = 0; q < 4; ++q) {
            unsigned v = single && q < 3 ? 0 : selector(id, p, q);
            int mapped = p && !out->alpha ? (q == 3 ? 6 : 7) : map_selector(v, p, q);
            if (mapped < 0) return RG64_F3D_MUX;
            m[p][q] = (unsigned)mapped;
        }
    }
    /* RGDS64 evaluates N64 cycle 1 (the second packed cycle) in 1-cycle mode. */
    out->combine_w0 = (m[0][0] << 5) | m[0][2];
    out->combine_w1 = (m[0][1] << 24) | (m[1][0] << 21)
        | (m[1][2] << 18) | (m[0][3] << 6) | (m[1][1] << 3) | m[1][3];
    return RG64_F3D_OK;
}

rg64_f3d_result rg64_f3d_vertices(uint32_t id, const float *input,
    size_t len, size_t triangles, rg64_vertex *out, size_t capacity)
{
    rg64_f3d_layout layout;
    rg64_f3d_result status = rg64_f3d_probe(id, &layout);
    if (status != RG64_F3D_OK)
        return status;
    if (triangles > SIZE_MAX / (3u * layout.stride_floats * sizeof(float)) ||
        triangles > PTRDIFF_MAX / (3u * sizeof(rg64_vertex)))
        return RG64_F3D_BAD_ARGUMENT;
    const size_t n = triangles * 3;
    if (len != n * layout.stride_floats || n > capacity || (n && (!input || !out)))
        return RG64_F3D_BAD_ARGUMENT;
    for (size_t i = 0; i < n; ++i) {
        const float *src = input + i * layout.stride_floats;
        for (unsigned j = 0; j < layout.stride_floats; ++j)
            if (!isfinite(src[j])) return RG64_F3D_BAD_VERTEX;
        if (layout.inputs) {
            const unsigned base = 4 + (layout.texture_mask ? 2 : 0);
            for (unsigned j = base; j < layout.stride_floats; ++j)
                if (src[j] < 0.0f || src[j] > 1.0f) return RG64_F3D_BAD_VERTEX;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        const float *src = input + i * layout.stride_floats;
        memcpy(out[i].position, src, sizeof out[i].position);
        memset(out[i].rgba, 255, sizeof out[i].rgba);
        unsigned base = 4;
        out[i].uv[0] = out[i].uv[1] = 0.0f;
        if (layout.texture_mask) {
            out[i].uv[0] = src[base++];
            out[i].uv[1] = src[base++];
        }
        if (layout.inputs)
            for (unsigned j = 0; j < 3 + layout.alpha; ++j)
                out[i].rgba[j] = (uint8_t)(src[base+j] * 255.0f + 0.5f);
    }
    return RG64_F3D_OK;
}

const char *rg64_f3d_reason(rg64_f3d_result result)
{
    switch (result) {
    case RG64_F3D_OK: return "candidate";
    case RG64_F3D_BAD_ARGUMENT: return "invalid shader ID or batch layout";
    case RG64_F3D_FOG: return "fog varying";
    case RG64_F3D_EDGE: return "texture-edge alpha behavior";
    case RG64_F3D_NOISE: return "noise shader";
    case RG64_F3D_MULTIPLE_INPUTS: return "multiple vertex color inputs";
    case RG64_F3D_MUX: return "unsupported combiner selector";
    case RG64_F3D_BAD_VERTEX: return "non-finite or out-of-range vertex";
    case RG64_F3D_RENDERER: return "renderer submission failed";
    default: return "unknown";
    }
}
