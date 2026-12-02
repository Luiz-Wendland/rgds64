#define _POSIX_C_SOURCE 200809L
#include "rgds_sdl_menu_input.h"
#include "rgds_menu.h"
#include <fcntl.h>
#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

void rgds_sdl_menu_input_init(RgdsSdlMenuInput *in, const char *f_override)
{
    *in = (RgdsSdlMenuInput){.evdev=-1, .f_button=SDL_CONTROLLER_BUTTON_GUIDE};
    if (f_override && *f_override) {
        const SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(f_override);
        if (b == SDL_CONTROLLER_BUTTON_BACK || b == SDL_CONTROLLER_BUTTON_GUIDE ||
            b == SDL_CONTROLLER_BUTTON_MISC1) {
            in->f_button = b;
            in->mapped_override = true;
        }
    }
}

void rgds_sdl_menu_input_close(RgdsSdlMenuInput *in)
{
    if (in->evdev >= 0)
        close(in->evdev);
    in->evdev = -1;
    if (in->pad)
        SDL_GameControllerClose(in->pad);
    in->pad = NULL;
    in->next_probe = 0;
}

bool rgds_sdl_menu_owns_pad(const RgdsSdlMenuInput *in, SDL_GameController *pad)
{
    return in->pad && in->pad == pad;
}

#define BITS_PER_LONG (8 * sizeof(unsigned long))
#define EVDEV_WORDS (KEY_MAX / BITS_PER_LONG + 1)
static bool evdev_key(const unsigned long *bits, unsigned key)
{
    return (bits[key / BITS_PER_LONG] >> (key % BITS_PER_LONG)) & 1;
}

static void probe_evdev(RgdsSdlMenuInput *in)
{
    if (in->mapped_override)
        return;
    const char *path = SDL_GameControllerPath(in->pad);
    const char prefix[] = "/dev/input/event";
    if (!path || strncmp(path, prefix, sizeof prefix - 1))
        return;
    const char *index = path + sizeof prefix - 1;
    if (!*index || strspn(index, "0123456789") != strlen(index))
        return;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0)
        return;
    unsigned long support[EVDEV_WORDS] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof support), support) >= 0 &&
        evdev_key(support, BTN_MODE) && evdev_key(support, BTN_START))
        in->evdev = fd;
    else
        close(fd);
}

uint16_t rgds_sdl_menu_poll(RgdsSdlMenuInput *in, bool *pad_disconnected)
{
    /* Apply pending SDL state exactly before sampling the menu and sharing the
     * handle with gameplay. Neither game mapping nor menu rendering pumps it. */
    SDL_GameControllerUpdate();
    *pad_disconnected = in->pad && !SDL_GameControllerGetAttached(in->pad);
    if (*pad_disconnected)
        rgds_sdl_menu_input_close(in);

    const Uint32 now = SDL_GetTicks();
    if (!in->pad && (!in->next_probe || SDL_TICKS_PASSED(now, in->next_probe))) {
        in->next_probe = now + 500;
        for (int i = 0, n = SDL_NumJoysticks(); i < n && !in->pad; ++i)
            if (SDL_IsGameController(i))
                in->pad = SDL_GameControllerOpen(i);
        if (in->pad)
            probe_evdev(in);
    }

    uint16_t held = 0;
    if (in->pad) {
#define PAD(button, flag) do { if (SDL_GameControllerGetButton(in->pad, (button))) held |= (flag); } while (0)
        unsigned long keys[EVDEV_WORDS] = {0};
        if (in->evdev >= 0 && ioctl(in->evdev, EVIOCGKEY(sizeof keys), keys) >= 0) {
            /* Read BananaOS BTN_MODE/START on the same event node; never grab it. */
            if (evdev_key(keys, BTN_MODE)) held |= RGDS_F;
            if (evdev_key(keys, BTN_START)) held |= RGDS_START;
        } else {
            PAD(in->f_button, RGDS_F);
            PAD(SDL_CONTROLLER_BUTTON_START, RGDS_START);
        }
        PAD(SDL_CONTROLLER_BUTTON_DPAD_UP, RGDS_UP);
        PAD(SDL_CONTROLLER_BUTTON_DPAD_DOWN, RGDS_DOWN);
        PAD(SDL_CONTROLLER_BUTTON_DPAD_LEFT, RGDS_LEFT);
        PAD(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, RGDS_RIGHT);
        PAD(SDL_CONTROLLER_BUTTON_B, RGDS_OK); /* east: Nintendo A */
        PAD(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, RGDS_TAB_PREV);
        PAD(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, RGDS_TAB_NEXT);
        PAD(SDL_CONTROLLER_BUTTON_A, RGDS_BACK); /* south: Nintendo B */
#undef PAD
    }
    return held;
}

uint16_t rgds_sdl_menu_key(SDL_Scancode key)
{
    switch (key) {
    case SDL_SCANCODE_F: return RGDS_F;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return RGDS_START;
    case SDL_SCANCODE_UP: return RGDS_UP;
    case SDL_SCANCODE_DOWN: return RGDS_DOWN;
    case SDL_SCANCODE_LEFT: return RGDS_LEFT;
    case SDL_SCANCODE_RIGHT: return RGDS_RIGHT;
    case SDL_SCANCODE_PAGEUP: return RGDS_TAB_PREV;
    case SDL_SCANCODE_PAGEDOWN: return RGDS_TAB_NEXT;
    case SDL_SCANCODE_SPACE: return RGDS_OK;
    case SDL_SCANCODE_BACKSPACE: return RGDS_BACK;
    case SDL_SCANCODE_ESCAPE: return RGDS_MENU;
    default: return 0;
    }
}

uint16_t rgds_sdl_menu_keys(RgdsSdlMenuInput *in, SDL_Scancode key, bool pressed)
{
    const uint16_t button = rgds_sdl_menu_key(key);
    if (pressed)
        in->keyboard |= button;
    else
        in->keyboard &= (uint16_t)~button;
    return in->keyboard;
}

void rgds_sdl_menu_reset_keys(RgdsSdlMenuInput *in)
{
    in->keyboard = 0;
}
