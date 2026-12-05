#ifndef RGDS_PORT_HOOKS_H
#define RGDS_PORT_HOOKS_H

#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Standalone-safe N64 scalar & struct forward declarations.
 * When included alongside converted N64 donor headers, their header guards
 * prevent duplicate typedefs under C11.
 */
#if !defined(PR_ULTRATYPES_H) && !defined(ULTRA64_ULTRATYPES_H)
typedef int16_t s16;
typedef int32_t s32;
typedef uint32_t u32;
#endif

#if !defined(PR_OS_THREAD_H) && !defined(ULTRA64_THREAD_H)
typedef s32 OSId;
typedef s32 OSPri;
typedef struct OSThread OSThread;
#endif

#if !defined(PR_SPTASK_H) && !defined(ULTRA64_SPTASK_H)
typedef struct OSTask OSTask;
#endif

#if !defined(PR_OS_PI_H) && !defined(ULTRA64_PI_H)
typedef struct OSIoMesg OSIoMesg;
#endif

#ifndef RGDS_PORT_THREAD_ENTRY_DEFINED
#define RGDS_PORT_THREAD_ENTRY_DEFINED
typedef void (*PortThreadEntry)(void* arg);
#endif

/* 8 shared P2.x hooks (MM + OoT) */
s32 PortRgds_RunGraphicsTask(OSTask* t);
s32 PortRgds_RunAudioTask(OSTask* t);
s32 PortRgds_SramTransfer(OSIoMesg* m, s32 dir);
s32 PortRgds_AudioSetRate(u32 rate);
s32 PortRgds_AudioQueuedFrames(u32* frames);
s32 PortRgds_AudioSubmit(const s16* pcm, u32 frames);
OSThread* PortRgds_CurrentThread(void);
s32 PortRgds_ThreadTransition(
    u32 op,
    OSThread* t,
    PortThreadEntry fn,
    void* arg,
    void* sp,
    OSId id,
    OSPri pri);

/* 4 MM-only FlashRAM hooks */
s32 PortRgds_FlashOpen(void);
s32 PortRgds_FlashRead(u32 offset, void* dst, size_t bytes);
s32 PortRgds_FlashWriteAtomic(u32 offset, const void* src, size_t bytes);
s32 PortRgds_FlashErase(u32 offset, size_t bytes);

typedef struct rgds_port_hooks_s {
    uint32_t abi_version;
    uint32_t struct_size;
    s32 (*run_graphics_task)(OSTask* t);
    s32 (*run_audio_task)(OSTask* t);
    s32 (*sram_transfer)(OSIoMesg* m, s32 dir);
    s32 (*audio_set_rate)(u32 rate);
    s32 (*audio_queued_frames)(u32* frames);
    s32 (*audio_submit)(const s16* pcm, u32 frames);
    OSThread* (*current_thread)(void);
    s32 (*thread_transition)(
        u32 op,
        OSThread* t,
        PortThreadEntry fn,
        void* arg,
        void* sp,
        OSId id,
        OSPri pri);
    s32 (*flash_open)(void);
    s32 (*flash_read)(u32 offset, void* dst, size_t bytes);
    s32 (*flash_write_atomic)(u32 offset, const void* src, size_t bytes);
    s32 (*flash_erase)(u32 offset, size_t bytes);
} rgds_port_hooks_t;

rgds_status_t rgds_runtime_bind_hooks(rgds_runtime_ctx_t* ctx, const rgds_port_hooks_t* hooks);
rgds_status_t rgds_runtime_get_hooks(const rgds_runtime_ctx_t* ctx, rgds_port_hooks_t* out_hooks);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_PORT_HOOKS_H */
