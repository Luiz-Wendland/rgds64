#ifndef RGDS_HUD_INCLUDED
#define RGDS_HUD_INCLUDED
#include "rgds_telemetry.h"
#include "rgds_menu_draw.h"
enum { RGDS_HUD_W=256,RGDS_HUD_H=192 };
void rgds_hud_draw(RgdsMenuRect rect,void *ctx,const RgdsTelemetrySample *v,double host_fps,unsigned target);
#endif
