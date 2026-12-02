/* ROM-free link gate for the real Kart SDL2 window backend.
 * No game, framebuffer renderer or runtime ROM data is linked here. */
#include "gfx_window_manager_api.h"
#include "mk64_race_panel.h"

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

bool mk64_hud_read_donor(Mk64RaceHud *p,bool with_art) { (void)p; (void)with_art; return false; }
const char *port_save_path(const char *name) { return name; }
void port_audio_out_gap(int unused) { (void)unused; }
void port_audio_backstop_enable(int unused) { (void)unused; }
int savestate_slot_exists(int slot) { (void)slot; return 0; }
int savestate_slot_valid(int slot) { (void)slot; return 0; }
void savestate_request_save(int slot) { (void)slot; }
void savestate_request_load(int slot) { (void)slot; }

int main(void)
{
    uint32_t width, height;
    gfx_sdl.get_dimensions(&width, &height);
    return width == 320 && height == 240 ? 0 : 1;
}
