#include "rgds_port_hooks.h"

static int rgds_load_hooks(rgds_runtime_ctx_t** out_ctx, rgds_port_hooks_t* out_hooks) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_active();
    if (out_ctx != NULL) {
        *out_ctx = ctx;
    }
    if (ctx == NULL) {
        return 0;
    }
    return rgds_runtime_get_hooks(ctx, out_hooks) == RGDS_OK;
}

static s32 rgds_fail_unimplemented(rgds_runtime_ctx_t* ctx, const char* hook_name) {
    if (ctx != NULL) {
        rgds_runtime_set_error(ctx, RGDS_ERR_UNIMPLEMENTED, hook_name);
    }
    return -1;
}

s32 PortRgds_RunGraphicsTask(OSTask* t) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.run_graphics_task == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_RunGraphicsTask unimplemented");
    }
    return hooks.run_graphics_task(t);
}

s32 PortRgds_RunAudioTask(OSTask* t) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.run_audio_task == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_RunAudioTask unimplemented");
    }
    return hooks.run_audio_task(t);
}

s32 PortRgds_SramTransfer(OSIoMesg* m, s32 dir) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.sram_transfer == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_SramTransfer unimplemented");
    }
    return hooks.sram_transfer(m, dir);
}

s32 PortRgds_AudioSetRate(u32 rate) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.audio_set_rate == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_AudioSetRate unimplemented");
    }
    return hooks.audio_set_rate(rate);
}

s32 PortRgds_AudioQueuedFrames(u32* frames) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (frames == NULL) {
        ctx = rgds_runtime_active();
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "PortRgds_AudioQueuedFrames null frames");
        }
        return -1;
    }
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.audio_queued_frames == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_AudioQueuedFrames unimplemented");
    }
    return hooks.audio_queued_frames(frames);
}

s32 PortRgds_AudioSubmit(const s16* pcm, u32 frames) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.audio_submit == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_AudioSubmit unimplemented");
    }
    return hooks.audio_submit(pcm, frames);
}

OSThread* PortRgds_CurrentThread(void) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.current_thread == NULL) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_UNIMPLEMENTED, "PortRgds_CurrentThread unimplemented");
        }
        return NULL;
    }
    return hooks.current_thread();
}

s32 PortRgds_ThreadTransition(
    u32 op,
    OSThread* t,
    PortThreadEntry fn,
    void* arg,
    void* sp,
    OSId id,
    OSPri pri) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.thread_transition == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_ThreadTransition unimplemented");
    }
    return hooks.thread_transition(op, t, fn, arg, sp, id, pri);
}

s32 PortRgds_FlashOpen(void) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.flash_open == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_FlashOpen unimplemented");
    }
    return hooks.flash_open();
}

s32 PortRgds_FlashRead(u32 offset, void* dst, size_t bytes) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.flash_read == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_FlashRead unimplemented");
    }
    return hooks.flash_read(offset, dst, bytes);
}

s32 PortRgds_FlashWriteAtomic(u32 offset, const void* src, size_t bytes) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.flash_write_atomic == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_FlashWriteAtomic unimplemented");
    }
    return hooks.flash_write_atomic(offset, src, bytes);
}

s32 PortRgds_FlashErase(u32 offset, size_t bytes) {
    rgds_runtime_ctx_t* ctx = NULL;
    rgds_port_hooks_t hooks = {0};
    if (!rgds_load_hooks(&ctx, &hooks) || hooks.flash_erase == NULL) {
        return rgds_fail_unimplemented(ctx, "PortRgds_FlashErase unimplemented");
    }
    return hooks.flash_erase(offset, bytes);
}
