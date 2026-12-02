#define _POSIX_C_SOURCE 200809L
#include "rgds_menu.h"
#include "rgds_menu_draw.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void tap(RgdsMenu *m, unsigned source, uint16_t buttons, unsigned expected)
{
    assert(rgds_menu_input(m, source, buttons) == expected);
    assert(rgds_menu_input(m, source, buttons) == 0);
    assert(rgds_menu_input(m, source, 0) == 0);
}

struct image { int w,h; unsigned fills, focus; };
static void box(void *data, int x, int y, int w, int h, unsigned rgb)
{
    struct image *i = data;
    assert(x >= 0 && y >= 0 && w > 0 && h > 0);
    assert(w <= i->w-x && h <= i->h-y && rgb <= 0xffffff);
    i->fills++;
    i->focus += rgb == 0x244c72;
}

int main(void)
{
    char dir[] = "/tmp/rgds-test-menu.XXXXXX";
    assert(mkdtemp(dir));
    char path[128];
    snprintf(path, sizeof path, "%s/menu.cfg", dir);
    RgdsMenu m;
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.page == RGDS_CLOSED && m.fps == 60 && !m.hud);
    tap(&m, 1, RGDS_F, 0);
    tap(&m, 1, RGDS_START, 0);
    assert(m.page == RGDS_CLOSED);
    rgds_menu_input(&m, 1, RGDS_F);
    tap(&m, 0, RGDS_START, 0);
    assert(m.page == RGDS_CLOSED);
    rgds_menu_input(&m, 1, RGDS_F|RGDS_START);
    assert(m.page == RGDS_MAIN && m.selected == RGDS_RESUME);
    assert(rgds_menu_input(&m, 1, RGDS_F|RGDS_START) == 0 && m.page == RGDS_MAIN);
    rgds_menu_input(&m, 1, RGDS_F);
    rgds_menu_input(&m, 1, RGDS_F|RGDS_START);
    assert(m.page == RGDS_MAIN);
    rgds_menu_input(&m, 1, 0);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_RIGHT, RGDS_CHANGED);
    assert(m.fps == 30);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_OK, RGDS_CHANGED);
    assert(m.hud && rgds_menu_store(&m));
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_OK, 0);
    assert(m.page == RGDS_CONTROLS);
    tap(&m, 1, RGDS_BACK, 0);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_OK, 0);
    assert(m.page == RGDS_CONFIRM_EXIT && m.selected == 0);
    tap(&m, 1, RGDS_OK, 0);
    assert(m.page == RGDS_MAIN);
    tap(&m, 1, RGDS_OK, 0);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_OK, RGDS_EXIT);
    rgds_menu_input(&m, 1, RGDS_F);
    rgds_menu_input(&m, 1, RGDS_F|RGDS_START);
    assert(m.page == RGDS_CLOSED && (rgds_menu_blocked(&m, 1) & RGDS_START));
    rgds_menu_input(&m, 1, 0);
    assert(!rgds_menu_blocked(&m, 1));
    rgds_menu_input(&m, 1, RGDS_START);
    rgds_menu_input(&m, 1, RGDS_START|RGDS_F);
    assert(m.page == RGDS_MAIN);
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.fps == 30 && m.hud);
    rgds_menu_init(&m, path, 30, 60, 60);
    assert(m.fps == 60 && m.hud);
    assert(rgds_menu_store(&m)); /* HUD-only persistence must not save the override */
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.fps == 30);
    FILE *f = fopen(path, "w");
    assert(f && fputs("RGDSM1 40 5\n", f) >= 0 && !fclose(f));
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.fps == 60 && !m.hud);
    const unsigned zelda[]={20,30,60};
    assert(rgds_menu_init_modes(&m,path,zelda,3,20,0));
    assert(m.fps==20&&!m.hud);
    tap(&m,0,RGDS_F|RGDS_START,0);
    tap(&m,0,RGDS_DOWN,0);
    tap(&m,0,RGDS_RIGHT,RGDS_CHANGED);assert(m.fps==30);
    tap(&m,0,RGDS_OK,RGDS_CHANGED);assert(m.fps==60);
    tap(&m,0,RGDS_RIGHT,RGDS_CHANGED);assert(m.fps==20);
    tap(&m,0,RGDS_LEFT,RGDS_CHANGED);assert(m.fps==60);
    assert(rgds_menu_store(&m));
    assert(rgds_menu_init_modes(&m,path,zelda,3,20,30));
    assert(m.fps==30&&m.preferred_fps==60&&rgds_menu_store(&m));
    assert(rgds_menu_init_modes(&m,path,zelda,3,20,0)&&m.fps==60);
    const unsigned invalid[]={20,20,60};
    assert(!rgds_menu_init_modes(&m,path,invalid,3,20,0)&&m.fps==60);
    assert(!rgds_menu_init_modes(&m,path,zelda,4,20,0)&&m.fps==60);
    assert(!rgds_menu_init_modes(&m,path,zelda,3,40,0)&&m.fps==60);
    rgds_menu_init(&m, path, 30, 60, 0);
    rgds_menu_enable_video(&m);
    tap(&m, 1, RGDS_MENU, 0);
    tap(&m, 1, RGDS_UP, 0); /* Exit stays one press up */
    assert(m.selected == RGDS_QUIT + 1);
    tap(&m, 1, RGDS_UP, 0);
    tap(&m, 1, RGDS_OK, 0);
    assert(m.page == RGDS_VIDEO);
    tap(&m, 1, RGDS_OK, RGDS_CHANGED);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_RIGHT, RGDS_CHANGED);
    assert(m.smooth_scale && m.integer_scale);
    tap(&m, 1, RGDS_BACK, 0);
    assert(m.page == RGDS_MAIN && m.selected == RGDS_QUIT);
    m.preferred_fps = 30;
    assert(rgds_menu_store(&m));
    rgds_menu_init(&m, path, 30, 60, 60);
    rgds_menu_enable_video(&m);
    assert(m.fps == 60 && m.preferred_fps == 30 && m.smooth_scale && m.integer_scale);
    rgds_menu_init(&m, path, 30, 60, 0);
    rgds_menu_enable_video(&m);
    assert(m.fps == 30 && m.smooth_scale && m.integer_scale);
    rgds_menu_enable_retro(&m);
    assert(m.retro_mode == RGDS_FX_OFF && m.retro_strength == 1);
    tap(&m, 1, RGDS_MENU, 0);
    tap(&m, 1, RGDS_UP, 0); /* Exit */
    tap(&m, 1, RGDS_UP, 0); /* Video */
    tap(&m, 1, RGDS_OK, 0);
    assert(m.page == RGDS_VIDEO);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_LEFT, RGDS_CHANGED);
    assert(m.retro_mode == RGDS_FX_CRT);
    tap(&m, 1, RGDS_RIGHT, RGDS_CHANGED);
    assert(m.retro_mode == RGDS_FX_OFF);
    tap(&m, 1, RGDS_RIGHT, RGDS_CHANGED);
    assert(m.retro_mode == RGDS_FX_SCANLINES);
    tap(&m, 1, RGDS_DOWN, 0);
    tap(&m, 1, RGDS_RIGHT, RGDS_CHANGED);
    assert(m.retro_strength == 2);
    assert(rgds_menu_store(&m));
    rgds_menu_init(&m, path, 30, 60, 60);
    rgds_menu_enable_retro(&m);
    assert(m.fps == 60 && m.preferred_fps == 30 && m.smooth_scale && m.integer_scale &&
           m.retro_mode == RGDS_FX_SCANLINES && m.retro_strength == 2);
    f = fopen(path, "w");
    assert(f && fputs("RGDSM1 30 1\nRGDSV1 1 1\nRGDSUI1 1\nRGDSCRT1 3 2\n", f) >= 0 && !fclose(f));
    rgds_menu_init(&m, path, 30, 60, 0);
    rgds_menu_enable_retro(&m);
    assert(m.fps == 30 && m.hud && m.smooth_scale && m.integer_scale && m.light_menu &&
           m.retro_mode == RGDS_FX_OFF && m.retro_strength == 1);
    assert(!unlink(path) && !rmdir(dir));

    const char *rows[] = {"Resume","30 FPS","HUD","Controls","Exit", NULL, "Test"};
    const int sizes[][2] = {{0,0},{56,50},{320,240},{640,480},{1024,768},
                             {1024,1536},{INT_MAX,INT_MAX}};
    for (unsigned n = 0; n < sizeof sizes / sizeof *sizes; ++n) {
        for (int picked = -1; picked < 7; ++picked) {
            struct image img = {sizes[n][0], sizes[n][1], 0, 0};
            rgds_menu_draw(box, &img, img.w, img.h, "RG DS MENU", rows, 7, picked,
                           "A: SELECT B: BACK");
            if (n)
                assert(img.fills && img.focus == (picked >= 0));
            rgds_menu_hud(box, &img, img.w, img.h, "SWAPS/S 60.0 | MAX 16.7 MS");
        }
    }
    for (unsigned n = 0; n < sizeof sizes / sizeof *sizes; ++n) {
        struct image old = {sizes[n][0], sizes[n][1], 0, 0}, detailed = old, next = old;
        rgds_menu_draw(box, &old, old.w, old.h, "SUPER MARIO 64",
                       rows, 5, 1, "A: OK  B: BACK");
        rgds_menu_draw_details(box, &detailed, detailed.w, detailed.h, "SUPER MARIO 64",
                               rows, 5, 1, "A: OK  B: BACK",
                               "30 ORIGINAL / 60 INTERPOLATED", "GAME: 30 HZ");
        rgds_menu_draw_details(box, &next, next.w, next.h, "SUPER MARIO 64",
                               rows, 5, 3, "A: OK  B: BACK",
                               "D-PAD: CLASSIC CAMERA", "STICK: MOVE MARIO");
        assert(detailed.focus == old.focus && next.focus == old.focus);
        if (n < 2) assert(detailed.fills == old.fills);
        else assert(detailed.fills > old.fills);
    }
    puts("menu chord, settings, exit confirmation and panel layout passed");
    return 0;
}
