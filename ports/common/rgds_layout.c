#include "rgds_layout.h"
#include <stdint.h>
int rgds_layout_panels(int w,int h,int tw,int th,RgdsRect *top,RgdsRect *bottom){
    if(!top||!bottom||w<=0||h<=0||tw<0||th<0||tw>w||th>h||(!tw!=!th))return 0;
    *top=(RgdsRect){0,0,tw?tw:w,th?th:h};
    *bottom=(RgdsRect){0,top->h,w,h-top->h};
    return 1;
}
int rgds_layout_fit(RgdsRect r,int aw,int ah,RgdsRect *out){
    if(!out||r.x<0||r.y<0||r.w<=0||r.h<=0||aw<=0||ah<=0||
       (int64_t)r.x+r.w>INT32_MAX||(int64_t)r.y+r.h>INT32_MAX)return 0;
    int w=r.w,h=r.h;
    if((int64_t)w*ah>(int64_t)h*aw)w=(int)((int64_t)h*aw/ah);
    else h=(int)((int64_t)w*ah/aw);
    if(!w||!h)return 0;
    *out=(RgdsRect){r.x+(r.w-w)/2,r.y+(r.h-h)/2,w,h};
    return 1;
}
