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
    /* Legacy migration and independent graphics persistence. */
    f = fopen(path, "w");
    assert(f && fputs("RGDSM1 30 1\n", f) >= 0 && !fclose(f));
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.fps == 30 && m.hud && m.video.resolution == 0);
    m.video_enabled = true;
    tap(&m, 0, RGDS_MENU, 0);
    for (int i = 0; i < 4; ++i) tap(&m, 0, RGDS_DOWN, 0);
    assert(m.selected == RGDS_GRAPHICS);
    tap(&m, 0, RGDS_OK, 0);
    assert(m.page == RGDS_GRAPHICS_PAGE);
    tap(&m, 0, RGDS_LEFT, RGDS_CHANGED);
    assert(m.video.resolution == 4);
    tap(&m, 0, RGDS_RIGHT, RGDS_CHANGED);
    tap(&m, 0, RGDS_RIGHT, RGDS_CHANGED);
    tap(&m, 0, RGDS_DOWN, 0);
    tap(&m, 0, RGDS_OK, RGDS_CHANGED);
    tap(&m, 0, RGDS_DOWN, 0);
    tap(&m, 0, RGDS_OK, RGDS_CHANGED);
    tap(&m, 0, RGDS_DOWN, 0);
    tap(&m, 0, RGDS_LEFT, RGDS_CHANGED);
    assert(m.video.postfx == RGDS_FX_LCD);
    tap(&m, 0, RGDS_DOWN, 0);
    tap(&m, 0, RGDS_RIGHT, RGDS_CHANGED);
    assert(m.video.strength == 2);
    assert(rgds_menu_store(&m));
    rgds_menu_init(&m, path, 30, 60, 60);
    assert(m.fps == 60 && m.preferred_fps == 30 && m.video.resolution == 1 &&
           m.video.integer_scale && m.video.linear_output &&
           m.video.postfx == RGDS_FX_LCD && m.video.strength == 2);
    f = fopen(path, "w");
    assert(f && fputs("RGDSM2 30 1 4 1 0\n", f) >= 0 && !fclose(f));
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.video.resolution == 4 && m.video.integer_scale &&
           m.video.postfx == RGDS_FX_OFF && m.video.strength == 1);
    f = fopen(path, "w");
    assert(f && fputs("RGDSM3 30 1 0 0 0 9 2\n", f) >= 0 && !fclose(f));
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.video.postfx == RGDS_FX_OFF && m.video.strength == 1);
    f = fopen(path, "w");
    assert(f && fputs("RGDSM2 30 1 9 0 0\n", f) >= 0 && !fclose(f));
    rgds_menu_init(&m, path, 30, 60, 0);
    assert(m.video.resolution == 0 && !m.video.integer_scale && !m.video.linear_output);
    assert(!unlink(path) && !rmdir(dir));
    const int expected[] = {320,640,800,960,1024};
    for (unsigned i = 0; i < RGDS_RES_COUNT; ++i) {
        int w = rgds_video_width(i), h = w * 3 / 4;
        assert(w == expected[i]);
        RgdsViewport fit = rgds_video_viewport(1024,768,w,h,false);
        assert(fit.x == 0 && fit.y == 0 && fit.w == 1024 && fit.h == 768);
        RgdsViewport integer = rgds_video_viewport(1024,768,w,h,true);
        assert(integer.w % w == 0 && integer.h % h == 0 &&
            integer.x * 2 + integer.w == 1024 && integer.y * 2 + integer.h == 768);
    }
    RgdsViewport small = rgds_video_viewport(320,240,1024,768,true);
    assert(small.w == 320 && small.h == 240);
    RgdsViewport wide = rgds_video_viewport(INT_MAX,768,320,240,false);
    assert(wide.w == 1024 && wide.h == 768);
    assert(rgds_video_viewport(0,768,320,240,true).w == 0);
    assert(rgds_video_width(999) == 320);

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
    puts("menu chord, settings, exit confirmation and panel layout passed");
    return 0;
}
