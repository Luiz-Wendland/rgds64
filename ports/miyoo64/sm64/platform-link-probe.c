/* Link-only platform probe. It contains neither SM64 data nor a game loop. */
#include "gfx_window_manager_api.h"

extern struct GfxWindowManagerAPI gfx_sdl;

int main(void)
{
    gfx_sdl.init("SM64 ARM64 platform probe", false);
    return 0;
}
