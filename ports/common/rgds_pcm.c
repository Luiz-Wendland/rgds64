#include "rgds_pcm.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

enum { BYTES_PER_FRAME=4, RETRY_MS=500, STALL_MS=1500, TRACE_MS=2000 };

static void later(rgds_pcm *p, Uint32 now, const char *where, const char *detail)
{
    ++p->failures;
    fprintf(stderr, "[rgds-audio] %s: %s (retry in %u ms; attempts=%u opens=%u)\n",
        where, detail, RETRY_MS, p->attempts, p->opens);
    if (p->id)
        SDL_CloseAudioDevice(p->id);
    p->id = 0;
    p->observed_queue = 0;
    p->retry = now + RETRY_MS;
    p->retry_pending = 1;
}

static void service(rgds_pcm *p)
{
    if (p->paused)
        return;
    const Uint32 now = SDL_GetTicks();
    if (p->id) {
        const Uint32 queued = SDL_GetQueuedAudioSize(p->id);
        if (SDL_GetAudioDeviceStatus(p->id) == SDL_AUDIO_STOPPED) {
            later(p, now, "device stopped", "SDL output disconnected");
            return;
        }
        if (queued < p->observed_queue && !p->drain_seen) {
            p->drain_seen=1;
            fputs("[rgds-audio] SDL queue draining; physical audibility not measured\n",stderr);
        }
        if (!queued || queued < p->observed_queue)
            p->progress = now;
        else if (now - p->progress >= STALL_MS) {
            ++p->stalls;
            later(p, now, "queue stalled", "no PCM drained for 1500 ms");
            return;
        }
        p->observed_queue = queued;
        return;
    }
    if (p->retry_pending && !SDL_TICKS_PASSED(now, p->retry))
        return;

    if (!SDL_GetCurrentAudioDriver()) {
        const char *driver = SDL_getenv("SDL_AUDIODRIVER");
        /* Default to the native ALSA route on BananaOS. An explicit SDL
         * override is useful for local testing without actual speakers. */
        if (SDL_AudioInit(driver && *driver ? driver : "alsa") != 0) {
            later(p, now, "SDL audio init", SDL_GetError());
            return;
        }
    }

    SDL_AudioSpec want = {0}, have = {0};
    want.freq = p->rate;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 512;
    /* No allowed changes to the application format: SDL converts to the
     * device format internally when needed. Counters remain at game rate. */
    ++p->attempts;
    p->id = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!p->id) {
        later(p, now, "SDL PCM open", SDL_GetError());
        return;
    }
    p->retry_pending = 0;
    p->progress = now;
    p->observed_queue = 0;
    ++p->opens;
    p->drain_seen=0;
    SDL_PauseAudioDevice(p->id, 0);
    const char *device = SDL_getenv("AUDIODEV");
    fprintf(stderr, "[rgds-audio] open #%u driver=%s route=%s mixer=%dHz s16le stereo\n",
            p->opens, SDL_GetCurrentAudioDriver(), device && *device ? device : "default", have.freq);
}

void rgds_pcm_start(rgds_pcm *p, int rate)
{
    *p = (rgds_pcm){.rate=rate};
    const char *trace = SDL_getenv("RGDS_AUDIO_TRACE");
    const char *device = SDL_getenv("RGDS_AUDIO_DEVICE");
    if (device && *device)
        SDL_setenv("AUDIODEV", device, 1);
    p->trace = trace && !strcmp(trace, "1");
    p->next_trace = SDL_GetTicks() + TRACE_MS;
    service(p);
}

void rgds_pcm_pause(rgds_pcm *p, int paused)
{
    if (p->paused == paused)
        return;
    p->paused = paused;
    p->progress = SDL_GetTicks();
    p->observed_queue = 0;
    if (p->id) {
        SDL_PauseAudioDevice(p->id, 1);
        SDL_ClearQueuedAudio(p->id);
        if (!paused) SDL_PauseAudioDevice(p->id,0);
    }
    if (!paused && !p->id) {
        /* Retry immediately at an explicit resume, rather than waiting for
         * a stale deadline from before suspend. Never change the ALSA route. */
        p->retry_pending=0;
        service(p);
    }
    fprintf(stderr,"[rgds-audio] %s device=%s queue=%u\n",paused?"pause":"resume",
        p->id?"open":"retry",p->id?SDL_GetQueuedAudioSize(p->id)/BYTES_PER_FRAME:0);
}

void rgds_pcm_close(rgds_pcm *p)
{
    if (p->id)
        SDL_CloseAudioDevice(p->id);
    p->id = 0;
    fprintf(stderr,"[rgds-audio] close attempts=%u opens=%u failures=%u stalls=%u submitted=%llu dropped=%llu\n",
        p->attempts,p->opens,p->failures,p->stalls,
        (unsigned long long)p->total_submitted,(unsigned long long)p->total_dropped);
}

unsigned rgds_pcm_buffered(rgds_pcm *p)
{
    service(p);
    return p->id ? SDL_GetQueuedAudioSize(p->id) / BYTES_PER_FRAME : 0;
}

void rgds_pcm_play(rgds_pcm *p, const uint8_t *data, size_t bytes)
{
    if (p->paused || !data || !bytes || bytes % BYTES_PER_FRAME || bytes > INT_MAX)
        return;
    service(p);
    const unsigned frames = (unsigned)bytes / BYTES_PER_FRAME;
    const Uint32 now = SDL_GetTicks();
    if (p->trace) {
        for (size_t i = 0; i < bytes; i += 2) {
            const unsigned raw = data[i] | ((unsigned)data[i+1] << 8);
            const int magnitude = raw < 32768u ? (int)raw : (int)(65536u-raw);
            if (magnitude > p->peak)
                p->peak = magnitude;
        }
    }
    if (!p->id || SDL_GetQueuedAudioSize(p->id) / BYTES_PER_FRAME >= (unsigned)p->rate / 6) {
        p->dropped += frames;
        p->total_dropped += frames;
    } else if (SDL_QueueAudio(p->id, data, (Uint32)bytes) != 0) {
        p->dropped += frames;
        p->total_dropped += frames;
        later(p, now, "SDL PCM write", SDL_GetError());
    } else {
        p->submitted += frames;
        p->total_submitted += frames;
        p->observed_queue = SDL_GetQueuedAudioSize(p->id);
    }
    if (p->trace && SDL_TICKS_PASSED(now, p->next_trace)) {
        fprintf(stderr, "[rgds-audio] peak=%d submitted=%u dropped=%u queue=%u opens=%u stalls=%u\n",
                p->peak, p->submitted, p->dropped, p->observed_queue/BYTES_PER_FRAME,
                p->opens, p->stalls);
        p->peak = 0;
        p->submitted = p->dropped = 0;
        p->next_trace = now + TRACE_MS;
    }
}
