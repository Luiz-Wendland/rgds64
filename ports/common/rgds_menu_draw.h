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

/* Row index, -1 outside/gap, -2 footer (nonempty footer layout). */
int rgds_menu_hit(int width,int height,int count,int selected,int x,int y);

/* Draw clipped bitmap text without menu chrome. */
void rgds_text_draw(RgdsMenuRect rect,void *ctx,int width,int height,int x,int y,int max_width,int scale,const char *text,unsigned rgb);

/* Draw a label at the upper-left of the panel; NULL/empty labels draw nothing. */
void rgds_menu_hud(RgdsMenuRect rect, void *ctx, int width, int height,
                   const char *label);

#ifdef __cplusplus
}
#endif

#endif
