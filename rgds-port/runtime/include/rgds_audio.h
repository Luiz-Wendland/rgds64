#ifndef RGDS_AUDIO_H
#define RGDS_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#include "rgds_port_hooks.h"
#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_AUDIO_DEFAULT_RATE       32000u
#define RGDS_AUDIO_CHANNELS           2u
#define RGDS_AUDIO_FRAME_BYTES        4u
#define RGDS_AUDIO_START_FRAMES       1024u
#define RGDS_AUDIO_MAX_QUEUED_FRAMES  6400u
#define RGDS_AUDIO_MAX_SUBMIT_BYTES   0x40000u
#define RGDS_AUDIO_MAX_SUBMIT_FRAMES  (RGDS_AUDIO_MAX_SUBMIT_BYTES / RGDS_AUDIO_FRAME_BYTES)
#define RGDS_AUDIO_DEFAULT_MARGIN     256
#define RGDS_AUDIO_MAX_TASK_CMDS      8192u

#ifndef M_AUDTASK
#define M_AUDTASK 2u
#endif

#if !defined(PR_SPTASK_H) && !defined(ULTRA64_SPTASK_H) && !defined(RGDS_OSTASK_DEFINED)
#define RGDS_OSTASK_DEFINED
typedef struct rgds_ostask_t_s {
    uint32_t type;
    uint32_t flags;
    uint64_t* ucode_boot;
    uint32_t ucode_boot_size;
    uint64_t* ucode;
    uint32_t ucode_size;
    uint64_t* ucode_data;
    uint32_t ucode_data_size;
    uint64_t* dram_stack;
    uint32_t dram_stack_size;
    uint64_t* output_buff;
    uint64_t* output_buff_size;
    uint64_t* data_ptr;
    uint32_t data_size;
    uint64_t* yield_data_ptr;
    uint32_t yield_data_size;
} rgds_ostask_t;

struct OSTask {
    rgds_ostask_t t;
    long long int force_structure_alignment;
};
#endif

/*
 * Pluggable audio output sink (SDL2 / ALSA / test device).
 *
 * open/close/set_paused are required; no silent no-op sink is provided when
 * omitted. If write_pcm is non-NULL, queued ring frames are pushed to it once
 * prebuffering (RGDS_AUDIO_START_FRAMES) completes; if NULL, frames remain in
 * the ring buffer until pulled via rgds_audio_pull_pcm().
 */
typedef struct rgds_audio_sink_s {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* name;
    int (*open)(void* user_ctx, uint32_t rate, uint16_t channels, uint16_t buffer_frames);
    void (*close)(void* user_ctx);
    int (*set_paused)(void* user_ctx, int paused);
    int (*set_rate)(void* user_ctx, uint32_t rate);
    int32_t (*write_pcm)(void* user_ctx, const int16_t* pcm, uint32_t frames);
    int (*clear)(void* user_ctx);
    int (*queued_frames)(void* user_ctx, uint32_t* out_frames);
    void* user_ctx;
} rgds_audio_sink_t;

typedef struct rgds_audio_stats_s {
    uint64_t submitted_frames;
    uint64_t rejected_frames;
    uint64_t underruns;
    uint64_t resyncs;
    uint64_t audio_tasks_run;
    uint32_t queued_frames;
    uint32_t primed_frames;
    uint32_t sample_rate;
    int started;
    int suspended;
} rgds_audio_stats_t;

extern int gPortAudioMargin;
extern uint32_t gPortPerfAudioUnderruns;
extern uint32_t gPortPerfAudioDrops;
extern volatile int gPortAudioResync;

/* Lifecycle */
rgds_status_t rgds_audio_init(rgds_runtime_ctx_t* ctx, const rgds_audio_sink_t* sink);
void rgds_audio_shutdown(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_audio_suspend(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_audio_resume(rgds_runtime_ctx_t* ctx);
int rgds_audio_is_initialized(void);

/* Subsystem registration (RGDS_SUBSYS_AUDIO) */
rgds_status_t rgds_audio_subsystem_register(
    rgds_runtime_ctx_t* ctx,
    const rgds_audio_sink_t* sink);

/* Hook implementations (bound into rgds_port_hooks_t by rgds_audio_init) */
s32 rgds_audio_run_task(OSTask* t);
s32 rgds_audio_set_rate(u32 rate);
s32 rgds_audio_queued_frames(u32* out_frames);
s32 rgds_audio_submit(const s16* pcm, u32 frames);

/* Pull-mode consumption & observability */
uint32_t rgds_audio_pull_pcm(int16_t* out_pcm, uint32_t max_frames);
rgds_status_t rgds_audio_resync(void);
rgds_audio_stats_t rgds_audio_get_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_AUDIO_H */
