#ifndef RGDS_PIXELS_H
#define RGDS_PIXELS_H
#include <stddef.h>
#include <stdint.h>

/* RGB is a numeric 0xRRGGBB value; RGBA is a byte stream. This works on
 * either host byte order and permits unsigned-char aliasing of uint32_t. */
static inline uint32_t rgds_rgba_word(uint32_t rgb)
{
    uint32_t word;
    uint8_t *p=(uint8_t *)&word;
    p[0]=(uint8_t)(rgb>>16);
    p[1]=(uint8_t)(rgb>>8);
    p[2]=(uint8_t)rgb;
    p[3]=255;
    return word;
}

/* Reuse the CPU skin's page as upload storage. Read both pixels before
 * overwriting either, including the middle row of an odd-height image. */
static inline void rgds_rgb_page_to_rgba_bottom_up(uint32_t *page,size_t w,size_t h)
{
    for(size_t y=0;y<h/2+(h&1u);y++){
        uint32_t *top=page+y*w,*bottom=page+(h-1-y)*w;
        for(size_t x=0;x<w;x++){
            const uint32_t a=top[x],b=bottom[x];
            top[x]=rgds_rgba_word(b);
            bottom[x]=rgds_rgba_word(a);
        }
    }
}
#endif
