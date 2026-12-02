#ifndef RGDS_PCM_H
#define RGDS_PCM_H

#include <SDL2/SDL.h>
#include <stddef.h>
#include <stdint.h>

/* SDL queued PCM for a fixed-rate game mixer. Single producer/thread.
 * The caller owns SDL's lifetime; close before calling SDL_Quit. */
typedef struct {
    SDL_AudioDeviceID id;
    Uint32 retry, progress, observed_queue, next_trace;
    int rate, retry_pending, trace, peak, paused;
    unsigned opens, stalls, submitted, dropped, attempts, failures;
    uint64_t total_submitted, total_dropped;
    int drain_seen;
} rgds_pcm;

void rgds_pcm_start(rgds_pcm *p, int rate);
void rgds_pcm_pause(rgds_pcm *p, int paused);
void rgds_pcm_close(rgds_pcm *p);
unsigned rgds_pcm_buffered(rgds_pcm *p); /* frames in application-rate stereo */
void rgds_pcm_play(rgds_pcm *p, const uint8_t *data, size_t bytes);

#endif
