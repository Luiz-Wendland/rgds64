#ifndef RGDS_GLES_PANELS_H
#define RGDS_GLES_PANELS_H
#include <stdbool.h>
#include <GLES3/gl3.h>
#include "rgds_menu_draw.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*RgdsPanelDraw)(RgdsMenuRect fill, void *fill_ctx,
                              int width, int height, void *user);
enum rgds_compose_result { RGDS_COMPOSE_SKIPPED, RGDS_COMPOSE_OK, RGDS_COMPOSE_BAD_STACK };

/* On the existing SDL thread/context, clear the default framebuffer, fit the
 * game FBO to the top panel (nearest), and optionally draw on the UI panel.
 * Leaves default framebuffer bound; restores color/scissor settings. Caller
 * owns the GL context, actual swap, diagnostics, and runtime lifecycle. */
enum rgds_compose_result rgds_gles_compose_panels(GLuint source,
    int source_w, int source_h, int drawable_w, int drawable_h,
    bool stacked, bool ui_on_top, RgdsPanelDraw draw, void *user,
    const char *top_hint);
/* Optional final-display scaling only; never changes the game FBO size. */
enum rgds_compose_result rgds_gles_compose_scaled(GLuint source,
    int source_w, int source_h, int drawable_w, int drawable_h,
    bool stacked, bool ui_on_top, RgdsPanelDraw draw, void *user,
    const char *top_hint, bool smooth, bool integer);
/* The callback may replace only the game-image blit. False falls back.
 * All menu drawing and state restoration remains in this compositor. */
typedef bool (*RgdsGamePlane)(void *ctx, int x, int y, int w, int h);
enum rgds_compose_result rgds_gles_compose_effect(GLuint source,
    int sw, int sh, int w, int h, bool stacked, bool ui_on_top,
    RgdsPanelDraw draw, void *user, const char *top_hint, bool smooth,
    bool integer, RgdsGamePlane effect, void *effect_ctx);
/* A prepared cached companion image. Destination coordinates are in
 * drawable pixels. Never reuse pixels from a previously swapped buffer. */
typedef struct {
    GLuint source;
    int sx,sy,sw,sh,x,y,w,h;
} RgdsBlitLayer;
enum rgds_compose_result rgds_gles_compose_layers(GLuint source,
    int sw,int sh,int w,int h,bool stacked,bool ui_on_top,
    RgdsPanelDraw draw,void *user,const char *top_hint,bool smooth,bool integer,
    RgdsGamePlane effect,void *effect_ctx,const RgdsBlitLayer *layer,
    bool skip_covered_clear);
#ifdef __cplusplus
}
#endif
#endif
