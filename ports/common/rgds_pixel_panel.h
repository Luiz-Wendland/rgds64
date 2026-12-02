#ifndef RGDS_PIXEL_PANEL_H
#define RGDS_PIXEL_PANEL_H
#include <GLES3/gl3.h>
#include <stdbool.h>
#include <stdint.h>
typedef struct { GLuint fbo, texture; int w, h; } RgdsPixelPanel;
/* Uploads a top-down RGBX canvas encoded as 0xXXRRGGBB; one GL thread. */
bool rgds_pixel_panel_upload(RgdsPixelPanel *, const uint32_t *, int w, int h);
void rgds_pixel_panel_draw(const RgdsPixelPanel *, int w, int h, int y);
void rgds_pixel_panel_destroy(RgdsPixelPanel *);
#endif
