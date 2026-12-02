#ifndef RGDS_DISPLAY_H
#define RGDS_DISPLAY_H
#include <SDL2/SDL.h>
#include <stdatomic.h>
#include <stddef.h>
typedef struct {
    SDL_Window *window;
    SDL_GLContext context;
    SDL_LogOutputFunction log;
    void *log_data;
    int video,logging;
    atomic_int in_swap,swap_error;
} RgdsDisplay;
/* Linux SDL/GLES owner-thread lifecycle; never owns game input or PCM.
 * Zero initialization required. Close even after partial startup failure. */
int rgds_display_open(RgdsDisplay *d,const char *title,int width,int height,int interval);
int rgds_display_size(RgdsDisplay *d,int *width,int *height);
int rgds_display_swap(RgdsDisplay *d);
int rgds_display_quit_requested(RgdsDisplay *d);
void rgds_display_close(RgdsDisplay *d);
#endif
