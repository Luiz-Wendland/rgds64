/* Host-only smoke run against a freshly prepared SM64 platform, no game. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GLES3/gl3.h>
#include <SDL2/SDL.h>
#include "gfx_window_manager_api.h"
#include "audio_api.h"
#include "audio_sdl.h"

extern struct GfxWindowManagerAPI gfx_sdl;
extern int rgds_sm64_fps(void);
extern void __real_SDL_GL_SwapWindow(SDL_Window *window);
static SDL_atomic_t phase, ticks, timer_checks, menu_visible, hud_visible;
static bool keyboard_start, expect_top;

static bool key_down(int scancode)
{
    if (scancode == 0x1c)
        keyboard_start = true;
    return true;
}
static bool key_up(int scancode)
{
    if (scancode == 0x1c)
        keyboard_start = false;
    return true;
}
static void reset_keys(void) { keyboard_start = false; }

void __wrap_SDL_GL_SwapWindow(SDL_Window *window)
{
    /* Bottom center is inside the menu card; top center is the game FBO. */
    unsigned char bottom[4], top[4], hud[4];
    glReadPixels(512, 384, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bottom);
    glReadPixels(512, 1152, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, top);
    glReadPixels(24, expect_top ? 1515 : 747, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, hud);
    assert(glGetError() == GL_NO_ERROR);
    bool upper_game = top[1] == 255 && top[0] == 0;
    bool lower_black = !(bottom[0] || bottom[1] || bottom[2]);
    if (expect_top ? !upper_game : !lower_black) {
        assert(expect_top ? lower_black : upper_game);
        SDL_AtomicSet(&menu_visible, 1);
    } else if (hud[0] || hud[1] || hud[2]) {
        SDL_AtomicSet(&hud_visible, 1);
    }
    __real_SDL_GL_SwapWindow(window);
}

static void key(SDL_Scancode scan, bool pressed)
{
    SDL_Event e = {0};
    e.type = pressed ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.state = pressed ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = scan;
    assert(SDL_PushEvent(&e) == 1);
}
static void tap(SDL_Scancode scan)
{
    key(scan, true);
    key(scan, false);
}

static Uint32 drive(Uint32 interval, void *unused)
{
    (void)unused;
    static int stage, frozen;
    const int n = SDL_AtomicGet(&ticks);
    switch (stage) {
    case 0:
        if (n < 4) return interval;
        tap(SDL_SCANCODE_F); /* F alone cannot pause or exit */
        frozen = n;
        break;
    case 1:
        if (n <= frozen) return interval;
        key(SDL_SCANCODE_F, true);
        tap(SDL_SCANCODE_RETURN);
        key(SDL_SCANCODE_F, false);
        break;
    case 2:
        if (!SDL_AtomicGet(&menu_visible)) return interval;
        frozen = n;
        break;
    case 3:
        assert(n == frozen);
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_RIGHT); /* 60 -> 30 */
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* HUD */
        break;
    case 4:
        assert(n == frozen);
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* Controls */
        break;
    case 5:
        assert(n == frozen);
        tap(SDL_SCANCODE_BACKSPACE);
        key(SDL_SCANCODE_F, true);
        tap(SDL_SCANCODE_RETURN);
        key(SDL_SCANCODE_F, false);
        SDL_AtomicSet(&phase, 1);
        break;
    default:
        if (n < frozen + 3) return interval;
        SDL_AtomicSet(&timer_checks, 1);
        tap(SDL_SCANCODE_ESCAPE);
        tap(SDL_SCANCODE_UP);
        tap(SDL_SCANCODE_SPACE); /* Exit -> confirmation */
        SDL_AtomicSet(&phase, 2);
        return 0;
    }
    ++stage;
    return interval;
}

static void tick(void)
{
    if (SDL_AtomicGet(&phase) == 1) {
        assert(rgds_sm64_fps() == 30);
        assert(!keyboard_start);
    }
    assert(gfx_sdl.start_frame());
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    gfx_sdl.swap_buffers_begin();
    SDL_AtomicIncRef(&ticks);
}

static Uint32 finish(Uint32 interval, void *unused)
{
    (void)unused;
    if (SDL_AtomicGet(&phase) != 2) return interval;
    assert(SDL_AtomicGet(&timer_checks) && SDL_AtomicGet(&menu_visible));
    tap(SDL_SCANCODE_DOWN);
    tap(SDL_SCANCODE_SPACE); /* confirm exit */
    return 0;
}

static void check_at_exit(void)
{
    assert(SDL_AtomicGet(&phase) == 2 && SDL_AtomicGet(&hud_visible));
    FILE *f = fopen("rgds-menu.cfg", "r");
    unsigned fps, hud;
    assert(f && fscanf(f, "RGDSM2 %u %u", &fps, &hud) == 2 && fps == 30 && hud == 1);
    assert(!fclose(f));
    puts("SDL/GLES stack smoke: overlay placement, held pause, keyboard chord, live 30, persisted and visible HUD, and confirmed exit passed");
}

int main(void)
{
    assert(!SDL_setenv("SDL_VIDEODRIVER", "offscreen", 1));
    assert(!SDL_setenv("SDL_AUDIODRIVER", "dummy", 1));
    assert(!SDL_setenv("SM64_RGDS_STACK", "1", 1));
    assert(!SDL_setenv("RGDS_SM64_FPS", "60", 1));
    const char *panel = SDL_getenv("RGDS_MENU_PANEL");
    expect_top = panel && !strcmp(panel, "top");
    gfx_sdl.init("RGDS menu platform smoke", false);
    assert(audio_sdl.init());
    gfx_sdl.set_keyboard_callbacks(key_down, key_up, reset_keys);
    assert(atexit(check_at_exit) == 0);
    assert(SDL_AddTimer(100, drive, NULL));
    assert(SDL_AddTimer(300, finish, NULL));
    gfx_sdl.main_loop(tick);
    return 1;
}
