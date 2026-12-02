#ifndef RGDS_VIDEO_H
#define RGDS_VIDEO_H
enum { RGDS_FX_OFF, RGDS_FX_SCANLINES, RGDS_FX_CRT, RGDS_FX_COUNT };
enum { RGDS_FX_STRENGTHS=3 };
typedef struct { int x,y,w,h; } RgdsViewport;
#endif
