#include "rgds_pcm.h"
#include <stdio.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "PCM check failed at line %d\n", __LINE__); return 1; } } while (0)

static int busy_once;
extern SDL_AudioDeviceID __real_SDL_OpenAudioDevice(const char *,int,const SDL_AudioSpec *,SDL_AudioSpec *,int);
SDL_AudioDeviceID __wrap_SDL_OpenAudioDevice(const char *dev,int capture,const SDL_AudioSpec *want,SDL_AudioSpec *have,int flags)
{
    if(busy_once){
        busy_once=0;
        SDL_SetError("ALSA: Device or resource busy (injected)");
        return 0;
    }
    return __real_SDL_OpenAudioDevice(dev,capture,want,have,flags);
}
int main(void)
{
    rgds_pcm p;
    uint8_t samples[4096] = {0x00, 0x20, 0x00, 0xe0};
    CHECK(SDL_Init(SDL_INIT_TIMER) == 0);
    CHECK(SDL_setenv("SDL_AUDIODRIVER", "no_such_driver", 1) == 0);
    rgds_pcm_start(&p, 32000);
    CHECK(!p.id && p.retry_pending && p.opens == 0);
    CHECK(SDL_setenv("SDL_AUDIODRIVER", "dummy", 1) == 0);
    SDL_Delay(550);
    (void)rgds_pcm_buffered(&p);
    CHECK(p.id && p.opens == 1);
    rgds_pcm_pause(&p, 1);
    CHECK(p.paused && SDL_GetAudioDeviceStatus(p.id) == SDL_AUDIO_PAUSED);
    rgds_pcm_play(&p, samples, sizeof samples);
    CHECK(rgds_pcm_buffered(&p) == 0);
    rgds_pcm_pause(&p, 0);
    CHECK(!p.paused && SDL_GetAudioDeviceStatus(p.id) == SDL_AUDIO_PLAYING && p.opens == 1);
    SDL_PauseAudioDevice(p.id, 1);
    rgds_pcm_play(&p, samples, sizeof samples);
    CHECK(p.observed_queue > 0);
    SDL_Delay(1550);
    CHECK(rgds_pcm_buffered(&p) == 0);
    CHECK(!p.id && p.stalls == 1);
    SDL_Delay(550);
    (void)rgds_pcm_buffered(&p);
    CHECK(p.id && p.opens == 2);
    rgds_pcm_play(&p, samples, sizeof samples);
    SDL_Delay(250);
    CHECK(rgds_pcm_buffered(&p) == 0);
    rgds_pcm_close(&p);
    busy_once=1;
    rgds_pcm_start(&p,32000);
    CHECK(!p.id && p.attempts==1 && p.failures==1);
    rgds_pcm_pause(&p,1);
    CHECK(!p.id && p.paused);
    rgds_pcm_pause(&p,0);
    CHECK(p.id && p.opens==1 && p.attempts==2);
    rgds_pcm_play(&p,samples,sizeof samples);
    SDL_Delay(250);
    CHECK(rgds_pcm_buffered(&p)==0 && p.drain_seen && p.total_submitted>0);
    rgds_pcm_close(&p);
    SDL_AudioQuit();
    SDL_Quit();
    puts("PCM init retry, stalled queue recovery and resubmission passed (SDL dummy)");
    return 0;
}
