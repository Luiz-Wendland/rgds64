#ifndef RGDS_MENU_DRAW_H
#define RGDS_MENU_DRAW_H

#ifdef __cplusplus
extern "C" {
#endif

/* Rectangles are clipped to the supplied panel. Colors are opaque 0xRRGGBB;
 * the panel origin is top-left. Backends may offset or batch rectangles. */
typedef void (*RgdsMenuRect)(void *ctx, int x, int y, int w, int h, unsigned rgb);

/* Draw a centered panel. Rows/title/footer use printable ASCII, with lowercase
 * folded to uppercase; long strings are clipped to the panel, not wrapped. */
void rgds_menu_draw(RgdsMenuRect rect, void *ctx, int width, int height,
                    const char *title, const char *const *rows, int row_count,
                    int selected, const char *footer);

/* Optional title-specific context. The detail area has two fixed lines, so
 * changing selection does not shift the menu. NULL strings leave blank lines. */
void rgds_menu_draw_details(RgdsMenuRect rect, void *ctx, int width, int height,
                            const char *title, const char *const *rows,
                            int row_count, int selected, const char *footer,
                            const char *detail, const char *note);

/* Draw a label at the upper-left of the panel; NULL/empty labels draw nothing. */
void rgds_menu_hud(RgdsMenuRect rect, void *ctx, int width, int height,
                   const char *label);

/* Cached diagnostic/companion card, 320x240 full or 320x120 compact.
 * History consists of completed swap intervals in chronological order. */
void rgds_menu_dashboard(RgdsMenuRect rect,void *ctx,int full,int companion,
    const char *const *status,unsigned status_count,
    const char *const *metrics,unsigned metric_count,
    const float *history,unsigned history_count,float target_ms);

#ifdef __cplusplus
}
#endif

#endif
