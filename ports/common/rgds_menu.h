#ifndef RGDS_MENU_H
#define RGDS_MENU_H
#include <stdbool.h>
#include <stdint.h>
enum { RGDS_FX_OFF, RGDS_FX_SCANLINES, RGDS_FX_CRT, RGDS_FX_COUNT };
enum { RGDS_FX_STRENGTHS=3 };

enum rgds_menu_button {
    RGDS_F=1u<<0, RGDS_START=1u<<1, RGDS_UP=1u<<2, RGDS_DOWN=1u<<3,
    RGDS_LEFT=1u<<4, RGDS_RIGHT=1u<<5, RGDS_OK=1u<<6, RGDS_BACK=1u<<7,
    RGDS_MENU=1u<<8, RGDS_TAB_PREV=1u<<9, RGDS_TAB_NEXT=1u<<10,
    RGDS_AUX_X=1u<<11, RGDS_AUX_Y=1u<<12,
    RGDS_AUX_L2=1u<<13, RGDS_AUX_R2=1u<<14
};
enum rgds_menu_page { RGDS_CLOSED, RGDS_MAIN, RGDS_CONTROLS, RGDS_CONFIRM_EXIT, RGDS_VIDEO };
enum rgds_menu_effect { RGDS_CHANGED=1, RGDS_EXIT=2 };
enum rgds_menu_row { RGDS_RESUME, RGDS_FPS, RGDS_HUD, RGDS_HELP, RGDS_QUIT, RGDS_ROWS };
enum { RGDS_MENU_SOURCES=2 };
typedef struct {
    unsigned fps, preferred_fps, normal_fps, smooth_fps;
    unsigned fps_count, fps_modes[3];
    bool hud, video_options, smooth_scale, integer_scale;
    bool external_navigation, light_menu, retro_options;
    unsigned retro_mode, retro_strength;
    enum rgds_menu_page page;
    unsigned selected;
    uint16_t held[RGDS_MENU_SOURCES], release[RGDS_MENU_SOURCES];
    const char *settings_path; /* trusted per-port local path, valid for this instance */
} RgdsMenu;
/* normal_fps and smooth_fps may be equal for a fixed-rate port. */
void rgds_menu_init(RgdsMenu *m, const char *path, unsigned normal_fps,
    unsigned smooth_fps, unsigned override_fps);
/* Per-port capabilities, not simulation speed: 1..3 ascending FPS targets.
 * Invalid mode lists are rejected without modifying m. */
bool rgds_menu_init_modes(RgdsMenu *m,const char *path,const unsigned *modes,
                         unsigned count,unsigned default_fps,unsigned override_fps);
/* Opt in only when the port applies both compositor options. */
void rgds_menu_enable_video(RgdsMenu *m);
/* Enable only in ports implementing the actual retro postprocess. */
void rgds_menu_enable_retro(RgdsMenu *m);
bool rgds_menu_store(const RgdsMenu *m);
/* Feed complete snapshots for each source, including on loss of focus/disconnect.
 * An F+START chord is recognized within one source only. */
unsigned rgds_menu_input(RgdsMenu *m, unsigned source, uint16_t held);
uint16_t rgds_menu_blocked(const RgdsMenu *m, unsigned source);
#endif
