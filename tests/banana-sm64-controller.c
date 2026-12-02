/* Host SDL virtual controller through the actual SM64 adapter, no game. */
#include <assert.h>
#include <stdio.h>
#include <SDL2/SDL.h>
#include <ultra64.h>
#include "controller_api.h"
#include "rgds_sm64_controls.h"
#include "../ports/common/rgds_menu.h"
#include <unistd.h>
#include <stdlib.h>

extern struct ControllerAPI controller_sdl;
static SDL_Joystick *stick;
static SDL_GameController *pad_handle;
static RgdsSm64Controls controls;
static uint16_t blocked;
const RgdsSm64Controls *rgds_sm64_controls_get(void) { return &controls; }
uint16_t rgds_sm64_game_blocked(void) { return blocked; }
SDL_GameController *rgds_sm64_game_pad(void) { return pad_handle; }

void rgds_sm64_mask_menu_pad(OSContPad *pad, SDL_GameController *controller)
{
    (void)pad;
    (void)controller; /* Pause-menu ownership is tested by the platform smoke. */
}
static void button(SDL_GameControllerButton id, Uint8 pressed)
{
    assert(SDL_JoystickSetVirtualButton(stick, id, pressed) == 0);
}
static OSContPad read_controller(void)
{
    SDL_GameControllerUpdate(); /* substitutes the real window loop in this unit test */
    OSContPad pad = {0};
    controller_sdl.read(&pad);
    return pad;
}

int main(void)
{
    rgds_sm64_controls_defaults(&controls);
    assert(SDL_Init(SDL_INIT_GAMECONTROLLER) == 0);
    controller_sdl.init();
    const int dev = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
        SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    assert(dev >= 0 && SDL_IsGameController(dev));
    stick = SDL_JoystickOpen(dev);
    pad_handle = SDL_GameControllerOpen(dev);
    assert(stick && pad_handle);
    const Uint16 camera = L_CBUTTONS | R_CBUTTONS | U_CBUTTONS | D_CBUTTONS;

    assert(SDL_JoystickSetVirtualAxis(stick, SDL_CONTROLLER_AXIS_LEFTX, 26000) == 0);
    assert(SDL_JoystickSetVirtualAxis(stick, SDL_CONTROLLER_AXIS_LEFTY, -25000) == 0);
    assert(SDL_JoystickSetVirtualAxis(stick, SDL_CONTROLLER_AXIS_RIGHTX, -32000) == 0);
    assert(SDL_JoystickSetVirtualAxis(stick, SDL_CONTROLLER_AXIS_RIGHTY, 32000) == 0);
    OSContPad p = read_controller();
    assert(p.stick_x > 0 && p.stick_y > 0 && !(p.button & camera));

    const SDL_GameControllerButton directions[] = {SDL_CONTROLLER_BUTTON_DPAD_LEFT,
        SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_UP,
        SDL_CONTROLLER_BUTTON_DPAD_DOWN};
    const Uint16 c[] = {L_CBUTTONS, R_CBUTTONS, U_CBUTTONS, D_CBUTTONS};
    for (unsigned i = 0; i < 4; ++i) {
        button(directions[i], 1);
        p = read_controller();
        assert((p.button & camera) == c[i] && p.stick_x > 0 && p.stick_y > 0);
        button(directions[i], 0);
    }
    button(SDL_CONTROLLER_BUTTON_B, 1);  /* physical east/A */
    assert((read_controller().button & (A_BUTTON | B_BUTTON)) == A_BUTTON);
    button(SDL_CONTROLLER_BUTTON_B, 0);
    button(SDL_CONTROLLER_BUTTON_A, 1);  /* physical south/B */
    assert((read_controller().button & (A_BUTTON | B_BUTTON)) == B_BUTTON);
    button(SDL_CONTROLLER_BUTTON_START, 1);
    button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 1);
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 1);
    assert((read_controller().button & (START_BUTTON | Z_TRIG | R_TRIG)) ==
           (START_BUTTON | Z_TRIG | R_TRIG));
    controls.map[SM64_PAD_A]=SM64_MAP_B;
    controls.map[SM64_PAD_B]=SM64_MAP_A;
    controls.map[SM64_PAD_X]=SM64_MAP_C_LEFT;
    button(SDL_CONTROLLER_BUTTON_A,0);
    button(SDL_CONTROLLER_BUTTON_B,1);
    button(SDL_CONTROLLER_BUTTON_Y,1);
    p=read_controller();
    assert((p.button&(A_BUTTON|B_BUTTON|L_CBUTTONS))==(B_BUTTON|L_CBUTTONS));
    blocked=RGDS_OK|RGDS_AUX_X;
    p=read_controller();
    assert(!(p.button&(A_BUTTON|B_BUTTON|L_CBUTTONS)));
    blocked=0;
    controls.map[SM64_PAD_L]=SM64_MAP_Z;
    controls.map[SM64_PAD_L2]=SM64_MAP_L;
    assert(SDL_JoystickSetVirtualAxis(stick,SDL_CONTROLLER_AXIS_TRIGGERLEFT,32767)==0);
    p=read_controller();
    assert((p.button&(Z_TRIG|L_TRIG))==(Z_TRIG|L_TRIG));
    blocked=RGDS_TAB_PREV;
    assert((read_controller().button&(Z_TRIG|L_TRIG))==L_TRIG);
    blocked=RGDS_AUX_L2;
    assert((read_controller().button&(Z_TRIG|L_TRIG))==Z_TRIG);
    blocked=0;
    controls.deadzone=4;
    assert(SDL_JoystickSetVirtualAxis(stick,SDL_CONTROLLER_AXIS_LEFTX,8000)==0);
    assert(SDL_JoystickSetVirtualAxis(stick,SDL_CONTROLLER_AXIS_LEFTY,0)==0);
    assert(!read_controller().stick_x);
    char cfgpath[]="/tmp/rgds-sm64-controls.XXXXXX";
    int fd=mkstemp(cfgpath); assert(fd>=0 && close(fd)==0);
    assert(rgds_sm64_controls_store(&controls,cfgpath));
    RgdsSm64Controls loaded;
    assert(rgds_sm64_controls_load(&loaded,cfgpath));
    assert(loaded.deadzone==4 && loaded.map[SM64_PAD_A]==SM64_MAP_B);
    FILE *f=fopen(cfgpath,"w");assert(f&&fputs("RGDSM64PAD1 9 9\n",f)>=0&&!fclose(f));
    assert(!rgds_sm64_controls_load(&loaded,cfgpath));
    assert(loaded.deadzone==1 && loaded.map[SM64_PAD_A]==SM64_MAP_A);
    assert(!unlink(cfgpath));
    SDL_GameControllerClose(pad_handle);
    pad_handle = NULL;
    SDL_JoystickClose(stick);
    assert(!SDL_JoystickDetachVirtual(dev));
    p = read_controller();
    assert(!(p.button | p.stick_x | p.stick_y));
    SDL_Quit();
    puts("SM64 RG DS standard mapping: physical A/B, C-buttons on D-pad and independent movement passed");
    return 0;
}
