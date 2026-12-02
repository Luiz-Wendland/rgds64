/* Link with the pinned upstream menu and the adapted renderer, never the game. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "miyoo.h"
#include "rgds_oot_skin.h"

int gx_brilho, gx_retro, miyoo_panel_h = 480, miyoo_panel_w = 640;
int port_opt_autosave, port_opt_idioma, port_opt_menu_theme, port_opt_retro_brightness_base;
double miyoo_now_ms(void) { return 0.0; }
int *port_option_ptr(const char *n) { (void)n; return NULL; }
int port_option_default(const char *n, int *v) { (void)n; (void)v; return 0; }
const char *port_option_help(const char *n) { (void)n; return ""; }
void port_options_default_diagnostics(void) {}
void port_options_save(void) {}
void port_ss_quit_request(void) {}
void port_ss_reset_request(void) {}
void port_ss_restart_request(void) {}
int port_ss_slot_info(int s, long *t) { (void)s; (void)t; return 0; }
int port_ss_slot_thumb(int s, uint16_t *p) { (void)s; (void)p; return 0; }
void port_ss_slot_request(int save, int slot) { (void)save; (void)slot; }
void miyoo_rumble_off(void) {}
int miyoo_screen_sys(const char *n) { (void)n; return 0; }
void port_update_cancel(void) {}
int port_update_check_start(int v) { (void)v; return 0; }
int port_update_download_start(void) { return 0; }
void port_update_forget_error(void) {}
int port_update_has_package(void) { return 0; }
int port_update_install(void) { return 0; }
void port_update_local_version(char *p, size_t n) { if (n) *p = 0; }
int port_update_state(long *got, long *total, int *err, int *need, int *has)
{
    *got = *total = 0; *err = *need = *has = 0;
    return MIYOO_UPST_IDLE;
}

static uint32_t donor[640*480], native[640*480];
static const RgdsOotTab tabs[] = {
    {.label="Save", .slots=RGDS_OOT_SAVE}, {.label="Load", .slots=RGDS_OOT_LOAD},
    {.label="General"}, {.label="Controls"}, {.label="Enhance"}, {.label="Fixes"},
    {.label="Cheats"}, {.label="Graphics"}
};

static void compare(RgdsOotMenu *m)
{
    const unsigned length = 640 * 480;
    for (unsigned i = 0; i < length; ++i) {
        const uint32_t c = 0x000c081f + ((i % 640) / 16) * 257;
        native[i] = donor[length - i - 1] = c;
    }
    miyoo_menu_render(donor);
    rgds_oot_skin_draw(m, native, 0);
    /* The only intentionally replaced text is the disabled save/load help
     * card. Compare every pixel outside the text area, including the card. */
    for (unsigned i = 0; i < length; ++i) {
        const unsigned y = i / 640;
        if (y >= 338 && y < 390) continue;
        if (native[i] != donor[length - i - 1]) {
            fprintf(stderr, "different pixel at %u,%u\n", i % 640, y);
            assert(native[i] == donor[length - i - 1]);
        }
    }
}

int main(void)
{
    RgdsOotMenu m = {.tabs=tabs, .tab_count=8};
    miyoo_menu_open();
    rgds_oot_skin_open(&m, 0);
    compare(&m);
    for (unsigned i = 0; i < 9; ++i) {
        miyoo_menu_key(MENU_K_DOWN);
        rgds_oot_skin_key(&m, RGDS_OOT_DOWN, 0);
        compare(&m);
    }
    miyoo_menu_key(MENU_K_TAB_NEXT);
    rgds_oot_skin_key(&m, RGDS_OOT_NEXT, 0);
    compare(&m);
    m.light = true;
    port_opt_menu_theme = 1;
    compare(&m);
    puts("Pixel parity: original palette, Save/Load scroll, thumbnails and footer (disabled help text excluded)");
}
