#include "rgds64_miyoo64_frame.h"
/* Preserve the existing handheld candidate API while both adapters use
 * the same target lifecycle. No per-game renderer state is introduced. */
int rg64_hh_frame_open(rg64_hh_frame *f,rg64 *r,int w,int h){return rg64_frame_open(f,r,w,h);}
void rg64_hh_frame_close(rg64_hh_frame *f){rg64_frame_close(f);}
int rg64_hh_frame_begin(rg64_hh_frame *f,const float rgba[4]){return rg64_frame_begin(f,rgba);}
int rg64_hh_clip_scissor(int tw,int th,int x,int y,int w,int h,int out[4]){
    return rg64_frame_clip_scissor(tw,th,x,y,w,h,out);
}
int rg64_hh_frame_scissor(rg64_hh_frame *f,int x,int y,int w,int h){return rg64_frame_scissor(f,x,y,w,h);}
int rg64_hh_frame_draw(rg64_hh_frame *f, const rg64_state *state,
    const rg64_material *material, const void *source, size_t bytes,
    size_t triangles, rg64_vertex *scratch, size_t scratch_capacity)
{
    if (!f || f->active != RG64_FRAME_DRAWING)
        return 0;
    return rg64_hh_submit_packed(f->renderer, state, material, source, bytes,
        triangles, f->width, f->height, scratch, scratch_capacity);
}


int rg64_hh_frame_end(rg64_hh_frame *f){return rg64_frame_end(f);}
int rg64_hh_frame_blit(rg64_hh_frame *f,int x,int y,int w,int h,int linear){return rg64_frame_blit(f,x,y,w,h,linear);}
