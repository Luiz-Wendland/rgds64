#ifndef RGDS_SDL_MENU_INPUT_H
#define RGDS_SDL_MENU_INPUT_H
#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game still owns its gameplay mapping. One SDL-loop thread owns this
 * instance, and calls poll after pumping events once per game/menu tick. */
typedef struct {
    SDL_GameController *pad;
    SDL_GameControllerButton f_button;
    int evdev;
    bool mapped_override;
    Uint32 next_probe;
    uint16_t keyboard;
} RgdsSdlMenuInput;

void rgds_sdl_menu_input_init(RgdsSdlMenuInput *in, const char *f_override);
void rgds_sdl_menu_input_close(RgdsSdlMenuInput *in);
uint16_t rgds_sdl_menu_poll(RgdsSdlMenuInput *in, bool *pad_disconnected);
bool rgds_sdl_menu_owns_pad(const RgdsSdlMenuInput *in, SDL_GameController *pad);
uint16_t rgds_sdl_menu_key(SDL_Scancode key);
uint16_t rgds_sdl_menu_keys(RgdsSdlMenuInput *in, SDL_Scancode key, bool pressed);
void rgds_sdl_menu_reset_keys(RgdsSdlMenuInput *in);
#ifdef __cplusplus
}
#endif
#endif
