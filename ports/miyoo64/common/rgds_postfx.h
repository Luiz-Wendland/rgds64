#ifndef RGDS_POSTFX_H
#define RGDS_POSTFX_H
#include <stdbool.h>
#include <GLES3/gl3.h>
#include "rgds_video.h"
typedef struct {
    GLuint program, vao, sampler;
    GLint image, output_size, mode, strength;
    bool attempted;
} RgdsPostfx;
/* Current GLES3 context. Caller owns framebuffer bindings; texture must
 * not be attached to the draw target. False selects the ordinary blit. */
bool rgds_postfx_draw(RgdsPostfx *fx, GLuint texture, RgdsViewport viewport,
                      unsigned mode, unsigned strength, bool linear);
void rgds_postfx_destroy(RgdsPostfx *fx);
#endif
