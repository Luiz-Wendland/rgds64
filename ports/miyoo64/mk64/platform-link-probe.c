/* ROM-free link gate for the real Kart SDL2 window backend.
 * No game, framebuffer renderer or runtime ROM data is linked here. */
#include "gfx_window_manager_api.h"

extern struct GfxWindowManagerAPI gfx_sdl;

int gfx_soft_bilinear, gfx_soft_magbilin, gfx_trace_frames, gfx_debug_frame;
unsigned int gPortPolls;

uint32_t *gfx_soft_get_framebuffer(int *w, int *h) { *w = *h = 0; return 0; }
void gfx_soft_dump_ppm(const char *path) { (void)path; }
void gfx_soft_set_render_res(int w, int h, int iw, int ih)
{ (void)w; (void)h; (void)iw; (void)ih; }
void controller_sdl_key(int key, bool down) { (void)key; (void)down; }
void port_request_exit(void) { }
void port_log_p1_pos(long frame) { (void)frame; }

int main(void)
{
    uint32_t width, height;
    gfx_sdl.get_dimensions(&width, &height);
    return width == 320 && height == 240 ? 0 : 1;
}
