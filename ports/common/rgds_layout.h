#ifndef RGDS_LAYOUT_H
#define RGDS_LAYOUT_H
typedef struct {int x,y,w,h;} RgdsRect;
/* Stacked-panel geometry and aspect-fit are independent of SDL/game. */
int rgds_layout_panels(int w,int h,int top_w,int top_h,RgdsRect *top,RgdsRect *bottom);
int rgds_layout_fit(RgdsRect region,int aspect_w,int aspect_h,RgdsRect *out);
#endif
