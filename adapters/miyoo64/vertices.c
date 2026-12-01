#include "rgds64_miyoo64.h"
#include <math.h>
#include <string.h>
#include <float.h>
#include <limits.h>

_Static_assert(CHAR_BIT == 8 && sizeof(float) == 4 && FLT_RADIX == 2 &&
               FLT_MANT_DIG == 24, "requires binary32");
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "Miyoo64 packed vertex adapter requires little endian"
#endif

typedef struct {
    float u,v;
    uint8_t rgba[4];
    float x,y,z,invw;
} soft_vertex;
_Static_assert(sizeof(soft_vertex) == RG64_HH_VERTEX_BYTES &&
    offsetof(soft_vertex,rgba) == 8 && offsetof(soft_vertex,x) == 12 &&
    offsetof(soft_vertex,invw) == 24, "unexpected SoftVtx layout");

rg64_hh_result rg64_hh_convert(const void *bytes, size_t len, size_t triangles,
    int width, int height, int textured, rg64_vertex *out, size_t capacity)
{
    if (width <= 0 || height <= 0 || triangles > SIZE_MAX / (3 * RG64_HH_VERTEX_BYTES))
        return RG64_HH_BAD_ARGUMENT;
    const size_t count = triangles * 3;
    if (len != count * RG64_HH_VERTEX_BYTES || capacity < count ||
        (count && (!bytes || !out)))
        return RG64_HH_BAD_ARGUMENT;
    const unsigned char *p = bytes;
    const float sx = 2.0f / (float)width, sy = 2.0f / (float)height;
    for (size_t i = 0; i < count; i += 3) {
        soft_vertex v[3];
        memcpy(v, p + i * RG64_HH_VERTEX_BYTES, sizeof v);
        int perspective = !!textured;
        for (int j = 0; j < 3; ++j) {
            const soft_vertex *a = &v[j];
            if (!isfinite(a->x) || !isfinite(a->y) || !isfinite(a->z) ||
                !isfinite(a->invw) || a->z < 0.0f || a->z > 1.0f ||
                (textured && (!isfinite(a->u) || !isfinite(a->v))))
                return RG64_HH_BAD_VERTEX;
            perspective &= a->invw > 0.0f;
        }
        /* Software uses affine shade even when UV is perspective-correct.
         * GLES smooth varyings cannot match both with the current core. */
        if (perspective && (v[0].invw != v[1].invw || v[0].invw != v[2].invw) &&
            (memcmp(v[0].rgba,v[1].rgba,4) || memcmp(v[0].rgba,v[2].rgba,4)))
            return RG64_HH_UNSUPPORTED_SHADE;
        for (int j = 0; j < 3; ++j) {
            const soft_vertex *a = &v[j];
            rg64_vertex *b = &out[i+j];
            const float w = perspective ? 1.0f / a->invw : 1.0f;
            b->position[0] = (a->x * sx - 1.0f) * w;
            b->position[1] = (1.0f - a->y * sy) * w;
            b->position[2] = (2.0f * a->z - 1.0f) * w;
            b->position[3] = w;
            if (!isfinite(w) || w <= 0.0f || !isfinite(b->position[0]) ||
                !isfinite(b->position[1]) || !isfinite(b->position[2]))
                return RG64_HH_BAD_VERTEX;
            b->uv[0] = textured ? a->u : 0.0f;
            b->uv[1] = textured ? a->v : 0.0f;
            memcpy(b->rgba,a->rgba,4);
        }
    }
    return RG64_HH_OK;
}
