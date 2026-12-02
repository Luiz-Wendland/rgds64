#ifndef RGDS_GLES_PIXEL_TRANSFER_H
#define RGDS_GLES_PIXEL_TRANSFER_H
#include <stdbool.h>
#include <GLES3/gl3.h>

/* Only used for cached UI updates/opening the menu. Don't assume the game
 * leaves pixel-store state or PBO bindings at their defaults. */
typedef struct {
    GLint buffer,alignment,row_length,skip_rows,skip_pixels;
    bool pack;
} RgdsPixelTransfer;

static inline RgdsPixelTransfer rgds_pixel_transfer_begin(bool pack)
{
    RgdsPixelTransfer s={.pack=pack};
    const GLenum target=pack?GL_PIXEL_PACK_BUFFER:GL_PIXEL_UNPACK_BUFFER;
    const GLenum alignment=pack?GL_PACK_ALIGNMENT:GL_UNPACK_ALIGNMENT;
    const GLenum row=pack?GL_PACK_ROW_LENGTH:GL_UNPACK_ROW_LENGTH;
    const GLenum skip_rows=pack?GL_PACK_SKIP_ROWS:GL_UNPACK_SKIP_ROWS;
    const GLenum skip_pixels=pack?GL_PACK_SKIP_PIXELS:GL_UNPACK_SKIP_PIXELS;
    glGetIntegerv(pack?GL_PIXEL_PACK_BUFFER_BINDING:GL_PIXEL_UNPACK_BUFFER_BINDING,&s.buffer);
    glGetIntegerv(alignment,&s.alignment);
    glGetIntegerv(row,&s.row_length);
    glGetIntegerv(skip_rows,&s.skip_rows);
    glGetIntegerv(skip_pixels,&s.skip_pixels);
    glBindBuffer(target,0);
    glPixelStorei(alignment,4);
    glPixelStorei(row,0);
    glPixelStorei(skip_rows,0);
    glPixelStorei(skip_pixels,0);
    return s;
}
static inline void rgds_pixel_transfer_end(RgdsPixelTransfer s)
{
    glPixelStorei(s.pack?GL_PACK_ALIGNMENT:GL_UNPACK_ALIGNMENT,s.alignment);
    glPixelStorei(s.pack?GL_PACK_ROW_LENGTH:GL_UNPACK_ROW_LENGTH,s.row_length);
    glPixelStorei(s.pack?GL_PACK_SKIP_ROWS:GL_UNPACK_SKIP_ROWS,s.skip_rows);
    glPixelStorei(s.pack?GL_PACK_SKIP_PIXELS:GL_UNPACK_SKIP_PIXELS,s.skip_pixels);
    glBindBuffer(s.pack?GL_PIXEL_PACK_BUFFER:GL_PIXEL_UNPACK_BUFFER,(GLuint)s.buffer);
}
#endif
