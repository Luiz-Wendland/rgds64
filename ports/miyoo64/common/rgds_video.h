#ifndef RGDS_VIDEO_H
#define RGDS_VIDEO_H
#include <stdbool.h>
#include <stdint.h>

enum { RGDS_RES_COUNT = 5 };
enum { RGDS_FX_OFF, RGDS_FX_SCANLINES, RGDS_FX_CRT, RGDS_FX_LCD, RGDS_FX_COUNT };
enum { RGDS_FX_STRENGTHS=3 };
typedef struct {
    unsigned resolution; /* index, not pixels */
    bool integer_scale, linear_output;
    unsigned postfx, strength;
} RgdsVideoSettings;
typedef struct { int x, y, w, h; } RgdsViewport;

/* All presets have exactly the original 4:3 aspect. */
static inline int rgds_video_width(unsigned preset)
{
    const int widths[RGDS_RES_COUNT] = {320, 640, 800, 960, 1024};
    return widths[preset < RGDS_RES_COUNT ? preset : 0];
}
static inline RgdsViewport rgds_video_viewport(int panel_w, int panel_h,
    int render_w, int render_h, bool integer_scale)
{
    RgdsViewport v = {0, 0, 0, 0};
    if (panel_w <= 0 || panel_h <= 0 || render_w <= 0 || render_h <= 0)
        return v;
    int scale = panel_w / render_w;
    if (panel_h / render_h < scale)
        scale = panel_h / render_h;
    if (integer_scale && scale > 0) {
        v.w = render_w * scale;
        v.h = render_h * scale;
    } else if ((int64_t)panel_w * render_h > (int64_t)panel_h * render_w) {
        v.w = (int)((int64_t)panel_h * render_w / render_h);
        v.h = panel_h;
    } else {
        v.w = panel_w;
        v.h = (int)((int64_t)panel_w * render_h / render_w);
    }
    v.x = (panel_w - v.w) / 2;
    v.y = (panel_h - v.h) / 2;
    return v;
}
#endif
