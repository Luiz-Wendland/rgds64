#ifndef RGDS_POSTFX_H
#define RGDS_POSTFX_H
#include <stdbool.h>
#include <GLES3/gl3.h>
#include "rgds_video.h"
#include "rgds_menu.h"
typedef struct {
    GLuint program, vao, sampler;
    GLint image, output_size, mode, strength;
    bool attempted, settings_valid, linear;
    unsigned last_mode,last_strength;
    int last_width,last_height;
} RgdsPostfx;
bool rgds_postfx_draw(RgdsPostfx *fx, GLuint texture, RgdsViewport viewport,
                      unsigned mode, unsigned strength, bool linear);
void rgds_postfx_destroy(RgdsPostfx *fx);
#endif
