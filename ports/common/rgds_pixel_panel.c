#include "rgds_pixel_panel.h"
#include <stddef.h>
#include <stdlib.h>
void rgds_pixel_panel_destroy(RgdsPixelPanel *p)
{
    glDeleteFramebuffers(1, &p->fbo);
    glDeleteTextures(1, &p->texture);
    *p = (RgdsPixelPanel){0};
}
bool rgds_pixel_panel_upload(RgdsPixelPanel *p, const uint32_t *pixels, int w, int h)
{
    if (!pixels || w <= 0 || h <= 0 || w > 1920 || h > 1920) return false;
    /* RGBA8 texture; convert each row without reading back GPU memory. */
    const size_t n = (size_t)w * h;
    if (!p->texture || p->w != w || p->h != h) {
        rgds_pixel_panel_destroy(p);
        glGenFramebuffers(1, &p->fbo);
        glGenTextures(1, &p->texture);
        glBindTexture(GL_TEXTURE_2D, p->texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
        glBindFramebuffer(GL_FRAMEBUFFER, p->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p->texture, 0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            rgds_pixel_panel_destroy(p);
            return false;
        }
        p->w=w;
        p->h=h;
    }
    /* Upload GL_BGRA if supplied by the driver would change portability;
       reuse one conversion buffer per GL thread instead. */
    static __thread uint32_t *rgba;
    static __thread size_t capacity;
    if (capacity < 4*n) {
        uint32_t *r = realloc(rgba, 4*n);
        if (!r) return false;
        rgba = r;
        capacity = 4*n;
    }
    for (int y=0; y<h; ++y) {
        uint32_t *restrict d = rgba + (size_t)(h-1-y)*w;
        const uint32_t *restrict s = pixels + (size_t)y*w;
        for (int x=0; x<w; ++x) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
            /* One word per texel, letting the compiler vectorize the RGB
               swizzle/opaque alpha instead of emitting four byte stores. */
            d[x] = __builtin_bswap32(s[x] << 8) | UINT32_C(0xff000000);
#else
            const uint32_t rgb = s[x];
            d[x] = (rgb << 8) | UINT32_C(0xff);
#endif
        }
    }
    glBindTexture(GL_TEXTURE_2D, p->texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return glGetError() == GL_NO_ERROR;
}
void rgds_pixel_panel_draw(const RgdsPixelPanel *p, int w, int h, int y)
{
    if (!p->fbo || w <= 0 || h <= 0) return;
    int dw = w, dh = w * p->h / p->w;
    if (dh > h) { dh = h; dw = h * p->w / p->h; }
    const int x = (w-dw)/2;
    y += (h-dh)/2;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, p->fbo);
    glBlitFramebuffer(0,0,p->w,p->h,x,y,x+dw,y+dh,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
}
