#include "rgds64_miyoo64_frame.h"

enum { FRAME_EMPTY, FRAME_DRAWING, FRAME_READY };

int rg64_hh_frame_open(rg64_hh_frame *f, rg64 *r, int width, int height)
{
    if (!f || f->renderer || !r || width <= 0 || height <= 0)
        return 0;
    uint32_t color = rg64_color_create(r, width, height);
    if (!color)
        return 0;
    uint32_t depth = rg64_depth_create(r, width, height);
    if (!depth) {
        rg64_color_delete(r, color);
        return 0;
    }
    *f = (rg64_hh_frame){ .renderer = r, .color = color, .depth = depth,
                         .width = width, .height = height };
    return 1;
}

void rg64_hh_frame_close(rg64_hh_frame *f)
{
    if (!f || !f->renderer)
        return;
    rg64 *r = f->renderer;
    rg64_bind_target(r, 0, 0);
    rg64_depth_delete(r, f->depth);
    rg64_color_delete(r, f->color);
    *f = (rg64_hh_frame){0};
}

int rg64_hh_frame_begin(rg64_hh_frame *f, const float rgba[4])
{
    if (!f || !f->renderer || !rgba || f->active == FRAME_DRAWING)
        return 0;
    f->active = FRAME_EMPTY;
    if (!rg64_bind_target(f->renderer, f->color, f->depth) ||
        !rg64_scissor(f->renderer, 0, 0, f->width, f->height) ||
        !rg64_clear(f->renderer, RG64_CLEAR_COLOR | RG64_CLEAR_DEPTH, rgba, 1.0f))
        return 0;
    f->active = FRAME_DRAWING;
    return 1;
}

int rg64_hh_clip_scissor(int tw, int th,
    int x, int y, int width, int height, int out[4])
{
    if (!out || tw <= 0 || th <= 0 || width < 0 || height < 0)
        return 0;
    int64_t x0 = x, y0 = y, x1 = x0 + width, y1 = y0 + height;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > tw) x1 = tw;
    if (y1 > th) y1 = th;
    if (x0 >= x1 || y0 >= y1) {
        out[0] = out[1] = out[2] = out[3] = 0;
    } else {
        out[0] = (int)x0;
        out[1] = (int)y0;
        out[2] = (int)(x1-x0);
        out[3] = (int)(y1-y0);
    }
    return 1;
}

int rg64_hh_frame_scissor(rg64_hh_frame *f, int x, int y, int width, int height)
{
    int box[4];
    return f && f->active == FRAME_DRAWING &&
        rg64_hh_clip_scissor(f->width, f->height, x, y, width, height, box) &&
        rg64_scissor(f->renderer, box[0], box[1], box[2], box[3]);
}

int rg64_hh_frame_draw(rg64_hh_frame *f, const rg64_state *state,
    const rg64_material *material, const void *source, size_t bytes,
    size_t triangles, rg64_vertex *scratch, size_t scratch_capacity)
{
    if (!f || f->active != FRAME_DRAWING)
        return 0;
    return rg64_hh_submit_packed(f->renderer, state, material, source, bytes,
        triangles, f->width, f->height, scratch, scratch_capacity);
}

int rg64_hh_frame_end(rg64_hh_frame *f)
{
    if (!f || f->active != FRAME_DRAWING)
        return 0;
    f->active = rg64_flush(f->renderer) ? FRAME_READY : FRAME_EMPTY;
    return f->active == FRAME_READY;
}

int rg64_hh_frame_blit(rg64_hh_frame *f, int x, int y, int width, int height,
    int linear)
{
    return f && f->active == FRAME_READY &&
        rg64_present_color(f->renderer, f->color, x, y, width, height, linear);
}
