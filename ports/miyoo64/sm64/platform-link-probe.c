/* Link-only platform probe. It contains neither SM64 data nor a game loop. */
#include "gfx_window_manager_api.h"

extern struct GfxWindowManagerAPI gfx_sdl;

int main(void)
{
    gfx_sdl.init("SM64 ARM64 platform probe", false);
    return 0;
}

/* Link-only stand-in for the game clock; the probe does not run gameplay. */
int rgds_sm64_fps(void)
{
    return 60;
}
