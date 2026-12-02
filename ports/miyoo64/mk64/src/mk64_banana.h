#pragma once
#include <SDL2/SDL.h>
#include <stdbool.h>
void mk64_banana_init(const char *name, int w, int h);
void mk64_banana_shutdown(void);
void mk64_banana_asset_error(const char *detail);
void mk64_banana_pace(void);
void mk64_banana_present(const Uint32 *pixels, int w, int h);
void mk64_banana_event(const SDL_Event *);
bool mk64_banana_pump_menu(void);
void mk64_banana_control(Uint16 *buttons, Sint8 *x, Sint8 *y);
