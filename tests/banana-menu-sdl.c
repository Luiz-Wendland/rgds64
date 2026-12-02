/* Host-only smoke run against a freshly prepared SM64 platform, no game. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GLES3/gl3.h>
#include <SDL2/SDL.h>
#include <ultra64.h>
#include "gfx_window_manager_api.h"
#include "audio_api.h"
#include "audio_sdl.h"
#include "controller_api.h"
#include "rgds_present_clock.h"
#include "rgds_sm64_status.h"

extern struct GfxWindowManagerAPI gfx_sdl;
extern int rgds_sm64_fps(void);
extern struct ControllerAPI controller_sdl;
extern void __real_SDL_GL_SwapWindow(SDL_Window *window);
static SDL_atomic_t phase, ticks, timer_checks, menu_visible, hud_visible, integer_border;
static bool keyboard_start, expect_top, virtual_test, rich_test, basic_test, single_test, reload_test;
static SDL_atomic_t status_seen, cleared_status, fast_seen, normal_seen;
static SDL_Joystick *joystick;
static int virtual_device = -1;
static SDL_AudioDeviceID audio_device;
static SDL_atomic_t audio_pauses, audio_resumes, pre_pause_window, resumed_clock, resumed_window;
static SDL_atomic_t held_seen, partial_seen, repressed_seen;
enum { PAD_HELD = 3, PAD_PARTIAL, PAD_RELEASED, PAD_REPRESSED, PAD_DONE };

extern SDL_AudioDeviceID __real_SDL_OpenAudioDevice(const char *, int,
    const SDL_AudioSpec *, SDL_AudioSpec *, int);
extern void __real_rgds_sm64_audio_pause(bool);
extern uint64_t __real_rgds_present_wait(RgdsPresentClock *, uint64_t,
    uint64_t, unsigned);
extern bool __real_rgds_swap_window_record(RgdsSwapWindow *, uint64_t,
    uint64_t, RgdsSwapSample *);

SDL_AudioDeviceID __wrap_SDL_OpenAudioDevice(const char *device, int capture,
    const SDL_AudioSpec *want, SDL_AudioSpec *have, int changes)
{
    audio_device = __real_SDL_OpenAudioDevice(device, capture, want, have, changes);
    return audio_device;
}

void __wrap_rgds_sm64_audio_pause(bool paused)
{
    __real_rgds_sm64_audio_pause(paused);
    assert(audio_device);
    assert(SDL_GetAudioDeviceStatus(audio_device) ==
           (paused ? SDL_AUDIO_PAUSED : SDL_AUDIO_PLAYING));
    if (paused) {
        /* The real PCM backend must discard pending samples and reject writes
         * until resume, rather than playing the buffered tail under the menu. */
        static const uint8_t pcm[128] = {1};
        assert(!SDL_GetQueuedAudioSize(audio_device));
        audio_sdl.play(pcm, sizeof pcm);
        assert(!SDL_GetQueuedAudioSize(audio_device));
        SDL_AtomicIncRef(&audio_pauses);
    } else {
        SDL_AtomicIncRef(&audio_resumes);
    }
}

uint64_t __wrap_rgds_present_wait(RgdsPresentClock *clock, uint64_t now,
    uint64_t frequency, unsigned rate)
{
    if (basic_test && SDL_AtomicGet(&phase)==1) {
        assert(rate==60);
        SDL_AtomicSet(&fast_seen,1);
    }
    if (virtual_test) {
        if (SDL_AtomicGet(&phase) < PAD_HELD) {
            assert(rate == 60);
        } else {
            assert(rate == 30);
            if (!SDL_AtomicGet(&resumed_clock)) {
                assert(!clock->deadline && !clock->frequency && !clock->remainder);
                SDL_AtomicSet(&resumed_clock, 1);
            }
        }
    }
    return __real_rgds_present_wait(clock, now, frequency, rate);
}

bool __wrap_rgds_swap_window_record(RgdsSwapWindow *window, uint64_t completed,
    uint64_t frequency, RgdsSwapSample *sample)
{
    if (virtual_test) {
        if (SDL_AtomicGet(&phase) < PAD_HELD) {
            if (window->intervals > 0)
                SDL_AtomicSet(&pre_pause_window, 1);
        } else if (!SDL_AtomicGet(&resumed_window)) {
            /* The pre-menu history was nonempty, but the first post-menu record
             * must begin a fresh window with no pause included in its maximum. */
            assert(!window->start && !window->previous && !window->intervals);
            SDL_AtomicSet(&resumed_window, 1);
        }
    }
    return __real_rgds_swap_window_record(window, completed, frequency, sample);
}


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
    unsigned char bottom[4]={0}, top[4]={0}, hud[4]={0}, border[4]={0};
    int w,h;SDL_GL_GetDrawableSize(window,&w,&h);
    const int panel_h=single_test?h:h/2;
    const int cy=h-panel_h/2;
    assert(w>32&&panel_h>32);
    if(!single_test)glReadPixels(w/2,panel_h/2,1,1,GL_RGBA,GL_UNSIGNED_BYTE,bottom);
    glReadPixels(w/2,cy,1,1,GL_RGBA,GL_UNSIGNED_BYTE,top);
    glReadPixels(24,(expect_top?h:panel_h)-21,1,1,GL_RGBA,GL_UNSIGNED_BYTE,hud);
    glReadPixels(2,cy,1,1,GL_RGBA,GL_UNSIGNED_BYTE,border);
    assert(glGetError() == GL_NO_ERROR);
    if (basic_test) {
        assert(top[1]==255 && top[0]==0);
        if (SDL_AtomicGet(&phase)==0 && (bottom[0]||bottom[1]||bottom[2]))
            SDL_AtomicSet(&status_seen,1);
        if (SDL_AtomicGet(&phase)==2 && !(bottom[0]||bottom[1]||bottom[2]))
            SDL_AtomicSet(&cleared_status,1);
        __real_SDL_GL_SwapWindow(window);
        return;
    }
    if (top[1] == 255 && (single_test||(!border[0] && !border[1] && !border[2])))
        SDL_AtomicSet(&integer_border, 1);
    bool upper_game = top[1] == 255 && top[0] == 0;
    bool lower_black = !(bottom[0] || bottom[1] || bottom[2]);
    /* The dashboard legitimately fills the lower screen during gameplay.
     * Distinguish it from the modal menu using the real PCM pause state. */
    if (SDL_GetAudioDeviceStatus(audio_device)==SDL_AUDIO_PAUSED) {
        assert(expect_top ? lower_black : upper_game);
        if(expect_top ? !upper_game : !lower_black)
            SDL_AtomicSet(&menu_visible, 1);
    } else {
        assert(upper_game);
        if(hud[0]||hud[2]||(!expect_top&&hud[1]))
            SDL_AtomicSet(&hud_visible,1);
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
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* Video */
        tap(SDL_SCANCODE_SPACE); /* Smooth filter */
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* Integer scale */
        break;
    case 6:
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

static Uint32 drive_rich(Uint32 interval, void *unused)
{
    (void)unused;
    static int stage, frozen;
    const int n = SDL_AtomicGet(&ticks);
    switch (stage) {
    case 0:
        if (n < 4) return interval;
        key(SDL_SCANCODE_F, true);
        tap(SDL_SCANCODE_RETURN);
        key(SDL_SCANCODE_F, false);
        break;
    case 1:
        if (!SDL_AtomicGet(&menu_visible)) return interval;
        frozen = n;
        tap(SDL_SCANCODE_PAGEUP); /* Save -> Graphics */
        tap(SDL_SCANCODE_RIGHT); /* 60 to 30 */
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* Smooth */
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* Integer */
        tap(SDL_SCANCODE_DOWN);
        tap(SDL_SCANCODE_SPACE); /* HUD */
        tap(SDL_SCANCODE_DOWN); /* Retro filter */
        tap(SDL_SCANCODE_RIGHT); /* Scanlines */
        tap(SDL_SCANCODE_RIGHT); /* CRT */
        tap(SDL_SCANCODE_RIGHT); /* Off */
        tap(SDL_SCANCODE_DOWN); /* Strength */
        tap(SDL_SCANCODE_RIGHT); /* High */
        break;
    case 2:
        assert(n == frozen);
        tap(SDL_SCANCODE_BACKSPACE);
        SDL_AtomicSet(&phase, 1);
        break;
    case 3:
        if (n < frozen + 4) return interval;
        tap(SDL_SCANCODE_ESCAPE); /* Reopen in Graphics */
        tap(SDL_SCANCODE_PAGEDOWN); /* Save */
        tap(SDL_SCANCODE_PAGEDOWN); /* Load */
        tap(SDL_SCANCODE_PAGEDOWN); /* General */
        tap(SDL_SCANCODE_SPACE); /* Light theme */
        tap(SDL_SCANCODE_UP); /* Wrap to Exit */
        tap(SDL_SCANCODE_SPACE); /* Arm, do not exit yet */
        break;
    default:
        assert(SDL_AtomicGet(&integer_border));
        SDL_AtomicSet(&phase, 2);
        tap(SDL_SCANCODE_SPACE);
        return 0;
    }
    ++stage;
    return interval;
}

/* Synthetic game ticks exercise the actual overlay and timing paths. */
static Uint32 drive_basics(Uint32 interval,void *unused)
{
    (void)unused;
    static int stage,frozen;
    int n=SDL_AtomicGet(&ticks);
    switch(stage){
    case 0:
        if(n<4||!SDL_AtomicGet(&status_seen))return interval;
        tap(SDL_SCANCODE_ESCAPE);
        break;
    case 1:
        frozen=n;
        tap(SDL_SCANCODE_PAGEDOWN); /* Save -> Load */
        tap(SDL_SCANCODE_PAGEDOWN); /* Load -> General */
        tap(SDL_SCANCODE_DOWN); /* Fast-forward */
        tap(SDL_SCANCODE_SPACE);
        SDL_AtomicSet(&phase,1);
        tap(SDL_SCANCODE_BACKSPACE);
        break;
    case 2:
        if(n<frozen+4||!SDL_AtomicGet(&fast_seen))return interval;
        tap(SDL_SCANCODE_ESCAPE);
        break;
    case 3:
        tap(SDL_SCANCODE_SPACE); /* Fast-forward off */
        SDL_AtomicSet(&phase,2);
        tap(SDL_SCANCODE_BACKSPACE);
        break;
    default:
        if(!SDL_AtomicGet(&normal_seen)||!SDL_AtomicGet(&cleared_status))return interval;
        SDL_Event quit={.type=SDL_QUIT};
        SDL_AtomicSet(&phase,3);
        assert(SDL_PushEvent(&quit)==1);
        return 0;
    }
    ++stage;
    return interval;
}

static void pad_button(SDL_GameControllerButton id, bool held)
{
    assert(!SDL_JoystickSetVirtualButton(joystick, id, held ? 1 : 0));
}

static Uint32 drive_pad(Uint32 interval, void *unused)
{
    (void)unused;
    static int stage, frozen;
    const int n = SDL_AtomicGet(&ticks);
    switch (stage) {
    case 0:
        if (n < 4) return interval;
        pad_button(SDL_CONTROLLER_BUTTON_GUIDE, true);
        frozen = n;
        break;
    case 1:
        if (n < frozen + 3) return interval; /* GUIDE/F alone is harmless */
        pad_button(SDL_CONTROLLER_BUTTON_START, true);
        break;
    case 2:
        if (!SDL_AtomicGet(&menu_visible)) return interval;
        assert(SDL_AtomicGet(&audio_pauses) == 1 && SDL_AtomicGet(&pre_pause_window));
        frozen = n;
        SDL_LockJoysticks();
        pad_button(SDL_CONTROLLER_BUTTON_GUIDE, false);
        pad_button(SDL_CONTROLLER_BUTTON_START, false);
        SDL_UnlockJoysticks();
        break;
    case 3:
        assert(n == frozen);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_DOWN, true);
        break;
    case 4:
        assert(n == frozen);
        SDL_LockJoysticks();
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_DOWN, false);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, true); /* 60 -> 30 */
        SDL_UnlockJoysticks();
        break;
    case 5:
        assert(n == frozen);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, true);
        break;
    case 6:
        assert(n == frozen);
        /* Close with the chord while both face buttons and the directions are
         * held. Process events/polling and check actual N64 pad bits in tick. */
        SDL_AtomicSet(&phase, PAD_HELD);
        SDL_LockJoysticks();
        pad_button(SDL_CONTROLLER_BUTTON_GUIDE, true);
        pad_button(SDL_CONTROLLER_BUTTON_START, true);
        pad_button(SDL_CONTROLLER_BUTTON_B, true); /* Nintendo A */
        pad_button(SDL_CONTROLLER_BUTTON_A, true); /* Nintendo B */
        SDL_UnlockJoysticks();
        break;
    case 7:
        if (n < frozen + 3) return interval;
        assert(SDL_AtomicGet(&held_seen));
        /* A partial F release must not hand START back to gameplay. */
        SDL_AtomicSet(&phase, PAD_PARTIAL);
        pad_button(SDL_CONTROLLER_BUTTON_GUIDE, false);
        frozen = n;
        break;
    case 8:
        if (n < frozen + 3) return interval;
        assert(SDL_AtomicGet(&partial_seen));
        SDL_AtomicSet(&phase, PAD_RELEASED);
        SDL_LockJoysticks();
        pad_button(SDL_CONTROLLER_BUTTON_START, false);
        pad_button(SDL_CONTROLLER_BUTTON_B, false);
        pad_button(SDL_CONTROLLER_BUTTON_A, false);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, false);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, false);
        SDL_UnlockJoysticks();
        frozen = n;
        break;
    case 9:
        if (n < frozen + 3) return interval;
        SDL_AtomicSet(&phase, PAD_REPRESSED);
        SDL_LockJoysticks();
        pad_button(SDL_CONTROLLER_BUTTON_START, true); /* No GUIDE this time. */
        pad_button(SDL_CONTROLLER_BUTTON_B, true);
        pad_button(SDL_CONTROLLER_BUTTON_A, true);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, true);
        pad_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, true);
        SDL_UnlockJoysticks();
        break;
    default:
        if (!SDL_AtomicGet(&repressed_seen)) return interval;
        SDL_AtomicSet(&phase, PAD_DONE);
        SDL_Event quit = {.type = SDL_QUIT};
        assert(SDL_PushEvent(&quit) == 1);
        return 0;
    }
    ++stage;
    return interval;
}

static void tick(void)
{
    if(reload_test)assert(rgds_sm64_fps()==30);
    if (virtual_test) {
        const int p = SDL_AtomicGet(&phase);
        const Uint16 actions = START_BUTTON | A_BUTTON | B_BUTTON | U_CBUTTONS |
                               D_CBUTTONS | L_CBUTTONS | R_CBUTTONS;
        OSContPad pad = {0};
        controller_sdl.read(&pad);
        if (p < PAD_HELD) {
            assert(rgds_sm64_fps() == 60);
            assert(!(pad.button & actions));
        } else {
            assert(rgds_sm64_fps() == 30);
            assert(SDL_AtomicGet(&audio_resumes) == 1);
            if (p == PAD_HELD || p == PAD_PARTIAL || p == PAD_RELEASED) {
                assert(!(pad.button & actions));
                if (p == PAD_HELD &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_GUIDE) &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_START) &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_A) &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_B) &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_DPAD_UP) &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_DPAD_RIGHT))
                    SDL_AtomicSet(&held_seen, 1);
                if (p == PAD_PARTIAL &&
                    !SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_GUIDE) &&
                    SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_START))
                    SDL_AtomicSet(&partial_seen, 1);
            } else if (p == PAD_REPRESSED) {
                const Uint16 expected = START_BUTTON | A_BUTTON | B_BUTTON |
                                        U_CBUTTONS | R_CBUTTONS;
                if (SDL_JoystickGetButton(joystick, SDL_CONTROLLER_BUTTON_START)) {
                    assert((pad.button & actions) == expected);
                    SDL_AtomicSet(&repressed_seen, 1);
                }
            }
        }
    }
    if (basic_test) {
        int p=SDL_AtomicGet(&phase);
        RgdsSm64Status s={.valid=p<2,.course=1,.level=9,.area=1,.act=2,
            .lives=4,.coins=17,.stars=9,.power=6,.course_stars=3};
        rgds_sm64_publish_status(&s);
        if(p==1){
            assert(rgds_sm64_fps()==30);
            assert(SDL_GetAudioDeviceStatus(audio_device)==SDL_AUDIO_PAUSED);
        }else if(p==2){
            assert(rgds_sm64_fps()==60);
            assert(SDL_GetAudioDeviceStatus(audio_device)==SDL_AUDIO_PLAYING);
            SDL_AtomicSet(&normal_seen,1);
        }
    }else if (SDL_AtomicGet(&phase) == 1) {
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
    if (rich_test) return 0;
    if (SDL_AtomicGet(&phase) != 2) return interval;
    assert(SDL_AtomicGet(&timer_checks) && SDL_AtomicGet(&menu_visible));
    tap(SDL_SCANCODE_DOWN);
    tap(SDL_SCANCODE_SPACE); /* confirm exit */
    return 0;
}

static void check_at_exit(void)
{
    if(reload_test){
        assert(SDL_AtomicGet(&hud_visible)&&SDL_AtomicGet(&integer_border));
        puts("Fresh process: saved 30 FPS, integer scale and HUD restored");
        return;
    }
    if(basic_test){
        assert(SDL_AtomicGet(&phase)==3&&SDL_AtomicGet(&status_seen)&&
            SDL_AtomicGet(&cleared_status)&&SDL_AtomicGet(&fast_seen)&&SDL_AtomicGet(&normal_seen));
        puts("SM64 basics: cached companion, 2x target/current poses, muted PCM and normal resume passed");
        return;
    }
    assert(SDL_AtomicGet(&phase) == (virtual_test ? PAD_DONE : 2));
    assert(SDL_AtomicGet(&hud_visible) && SDL_AtomicGet(&menu_visible));
    FILE *f = fopen("rgds-menu.cfg", "r");
    unsigned fps, hud, smooth, integer;
    assert(f && fscanf(f, "RGDSM1 %u %u RGDSV1 %u %u", &fps, &hud, &smooth, &integer) == 4);
    assert(fps == 30 && hud == 1);
    assert(smooth == !virtual_test && integer == !virtual_test);
    if (!virtual_test) assert(SDL_AtomicGet(&integer_border));
    unsigned light;
    assert(fscanf(f, " RGDSUI1 %u", &light) == 1 && light == rich_test);
    unsigned retro, strength;
    assert(fscanf(f, " RGDSCRT1 %u %u", &retro, &strength) == 2);
    assert(retro == 0 && strength == (rich_test ? 2u : 1u));
    assert(!fclose(f));
    if (virtual_test) {
        assert(SDL_AtomicGet(&audio_pauses) == 1 && SDL_AtomicGet(&audio_resumes) == 1);
        assert(SDL_AtomicGet(&resumed_clock) && SDL_AtomicGet(&resumed_window));
        assert(SDL_AtomicGet(&repressed_seen));
        SDL_JoystickClose(joystick);
        assert(!SDL_JoystickDetachVirtual(virtual_device));
        puts("SDL/GLES virtual pad: harmless GUIDE, chord pause + dummy PCM, 60->30 and fresh timers, held input suppressed until release/repress");
    } else if (rich_test) {
        puts("SDL/GLES red menu: pause, tab navigation, live video settings, light theme and confirmed exit passed");
    } else {
        puts("SDL/GLES stack smoke: overlay placement, held pause, keyboard chord, live 30, persisted and visible HUD, and confirmed exit passed");
    }
}

static Uint32 drive_reload(Uint32 interval,void *unused)
{
    (void)unused;
    if(SDL_AtomicGet(&ticks)<4||!SDL_AtomicGet(&hud_visible)||!SDL_AtomicGet(&integer_border))
        return interval;
    SDL_Event quit={.type=SDL_QUIT};
    assert(SDL_PushEvent(&quit)==1);
    return 0;
}
static Uint32 next_drive,next_finish,drive_interval;
static Uint32 (*drive_fn)(Uint32,void *);
static bool finish_enabled;
extern int __real_SDL_PollEvent(SDL_Event *);
int __wrap_SDL_PollEvent(SDL_Event *event)
{
    Uint32 now=SDL_GetTicks();
    if(drive_fn&&SDL_TICKS_PASSED(now,next_drive)){
        Uint32 again=drive_fn(drive_interval,NULL);
        if(again)next_drive=now+again;
        else drive_fn=NULL;
    }
    if(finish_enabled&&SDL_TICKS_PASSED(now,next_finish)){
        Uint32 again=finish(300,NULL);
        if(again)next_finish=now+again;
        else finish_enabled=false;
    }
    return __real_SDL_PollEvent(event);
}
int main(void)
{
    rich_test = getenv("RGDS_TEST_RICH") != NULL;
    basic_test = getenv("RGDS_TEST_BASICS") != NULL;
    assert(!SDL_setenv("SDL_VIDEODRIVER", "offscreen", 1));
    assert(!SDL_setenv("SDL_AUDIODRIVER", "dummy", 1));
    single_test=getenv("RGDS_TEST_SINGLE")!=NULL;
    assert(!SDL_setenv("SM64_RGDS_STACK",single_test?"0":"1",1));
    reload_test=getenv("RGDS_TEST_RELOAD")!=NULL;
    assert(!SDL_setenv("RGDS_SM64_FPS",reload_test?"":"60",1));
    virtual_test = SDL_getenv("RGDS_TEST_VIRTUAL_PAD") != NULL;
    if (virtual_test) {
        /* Start a HUD interval before pausing; resume must not time from it. */
        FILE *f = fopen("rgds-menu.cfg", "w");
        assert(f && fputs("RGDSM1 60 1\n", f) >= 0 && !fclose(f));
        assert(!SDL_setenv("RGDS_MENU_F_BUTTON", "guide", 1));
    }
    const char *panel = SDL_getenv("RGDS_MENU_PANEL");
    expect_top = panel && !strcmp(panel, "top");
    gfx_sdl.init("RGDS menu platform smoke", false);
    assert(audio_sdl.init());
    assert(audio_device && SDL_GetAudioDeviceStatus(audio_device) == SDL_AUDIO_PLAYING);
    if (virtual_test) {
        controller_sdl.init();
        virtual_device = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
            SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
        assert(virtual_device >= 0 && SDL_IsGameController(virtual_device));
        joystick = SDL_JoystickOpen(virtual_device);
        assert(joystick);
    }
    gfx_sdl.set_keyboard_callbacks(key_down, key_up, reset_keys);
    assert(atexit(check_at_exit) == 0);
    drive_interval=basic_test?150:100;
    drive_fn=reload_test?drive_reload:basic_test?drive_basics:virtual_test?drive_pad:rich_test?drive_rich:drive;
    next_drive=SDL_GetTicks()+drive_interval;
    finish_enabled=!basic_test&&!virtual_test&&!reload_test;
    next_finish=SDL_GetTicks()+300;
    gfx_sdl.main_loop(tick);
    return 1;
}
