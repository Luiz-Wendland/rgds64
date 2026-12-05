#include "rgds_core_subsystem.h"
#include "rgds_dma_vrom.h"
#include "rgds_events.h"
#include "rgds_memory.h"
#include "rgds_port_hooks.h"
#include "rgds_scheduler.h"

#include <string.h>

static int32_t core_deliver_mesg(void* queue, uintptr_t msg, void* user_ctx) {
    (void)user_ctx;
    if (queue == NULL) {
        return -1;
    }
    rgds_status_t st = rgds_sched_mesg_send(
        (rgds_mesg_queue_t*)queue,
        (rgds_mesg_t)msg,
        OS_MESG_NOBLOCK);
    return (st == RGDS_OK) ? 0 : -1;
}

static uint32_t core_sched_pump_events(void* user_ctx) {
    (void)user_ctx;
    return rgds_events_pump();
}

static uint64_t core_sched_next_deadline(void* user_ctx) {
    (void)user_ctx;
    return rgds_events_next_deadline_ns();
}

static uint64_t core_sched_monotonic_ns(void* user_ctx) {
    (void)user_ctx;
    return rgds_events_monotonic_ns();
}

static rgds_status_t core_vtable_pump_events(void* impl_ctx) {
    (void)impl_ctx;
    (void)rgds_sched_pump();
    return RGDS_OK;
}

static uint64_t core_vtable_monotonic_ns(void* impl_ctx) {
    (void)impl_ctx;
    return rgds_events_monotonic_ns();
}

static const rgds_core_vtable_t g_core_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_core_vtable_t),
    .alloc_low_arena = rgds_memory_alloc_low_arena,
    .free_low_arena = rgds_memory_free_low_arena,
    .pump_events = core_vtable_pump_events,
    .monotonic_ns = core_vtable_monotonic_ns
};

static void core_unbind_hooks_and_callbacks(rgds_runtime_ctx_t* ctx) {
    rgds_sched_set_event_source(NULL, NULL, NULL, NULL);
    rgds_events_set_delivery_callback(NULL, NULL);
    if (ctx != NULL) {
        (void)rgds_dma_set_notify_callback(ctx, NULL, NULL);
        rgds_port_hooks_t hooks = {0};
        if (rgds_runtime_get_hooks(ctx, &hooks) == RGDS_OK) {
            hooks.current_thread = NULL;
            hooks.thread_transition = NULL;
            (void)rgds_runtime_bind_hooks(ctx, &hooks);
        }
    }
}

static rgds_status_t core_subsys_init(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)runtime_ctx;
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_status_t st = rgds_memory_init(ctx);
    if (st != RGDS_OK) {
        return st;
    }

    st = rgds_dma_vrom_init(ctx);
    if (st != RGDS_OK) {
        rgds_memory_shutdown(ctx);
        return st;
    }

    st = rgds_events_init(ctx);
    if (st != RGDS_OK) {
        rgds_dma_vrom_shutdown(ctx);
        rgds_memory_shutdown(ctx);
        return st;
    }

    st = rgds_sched_init(ctx);
    if (st != RGDS_OK) {
        rgds_events_shutdown(ctx);
        rgds_dma_vrom_shutdown(ctx);
        rgds_memory_shutdown(ctx);
        return st;
    }

    st = rgds_dma_set_notify_callback(ctx, core_deliver_mesg, NULL);
    if (st != RGDS_OK) {
        rgds_sched_shutdown(ctx);
        rgds_events_shutdown(ctx);
        rgds_dma_vrom_shutdown(ctx);
        rgds_memory_shutdown(ctx);
        return st;
    }

    rgds_events_set_delivery_callback(core_deliver_mesg, NULL);
    rgds_sched_set_event_source(
        core_sched_pump_events,
        core_sched_next_deadline,
        core_sched_monotonic_ns,
        NULL);

    rgds_port_hooks_t hooks = {0};
    if (rgds_runtime_get_hooks(ctx, &hooks) != RGDS_OK) {
        memset(&hooks, 0, sizeof(hooks));
        hooks.abi_version = RGDS_RUNTIME_ABI_VERSION;
        hooks.struct_size = sizeof(rgds_port_hooks_t);
    }
    hooks.current_thread = rgds_sched_current_thread;
    hooks.thread_transition = rgds_sched_thread_transition;

    st = rgds_runtime_bind_hooks(ctx, &hooks);
    if (st != RGDS_OK) {
        core_unbind_hooks_and_callbacks(ctx);
        rgds_sched_shutdown(ctx);
        rgds_events_shutdown(ctx);
        rgds_dma_vrom_shutdown(ctx);
        rgds_memory_shutdown(ctx);
        return st;
    }

    return RGDS_OK;
}

static void core_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)runtime_ctx;
    core_unbind_hooks_and_callbacks(ctx);
    rgds_sched_shutdown(ctx);
    rgds_events_shutdown(ctx);
    rgds_dma_vrom_shutdown(ctx);
    rgds_memory_shutdown(ctx);
}

static rgds_status_t core_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    return rgds_events_suspend((rgds_runtime_ctx_t*)runtime_ctx);
}

static rgds_status_t core_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    return rgds_events_resume((rgds_runtime_ctx_t*)runtime_ctx);
}

static const rgds_subsystem_desc_t g_core_subsystem_desc = {
    .id = RGDS_SUBSYS_CORE,
    .name = "core",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 0u,
    .deps = {0},
    .init = core_subsys_init,
    .shutdown = core_subsys_shutdown,
    .suspend = core_subsys_suspend,
    .resume = core_subsys_resume,
    .impl_ctx = NULL,
    .vtable = &g_core_vtable
};

const rgds_subsystem_desc_t* rgds_core_subsystem_descriptor(void) {
    return &g_core_subsystem_desc;
}

rgds_status_t rgds_core_subsystem_register(rgds_runtime_ctx_t* ctx) {
    return rgds_runtime_register_subsystem(ctx, &g_core_subsystem_desc);
}

rgds_status_t rgds_runtime_register_builtin_subsystems(rgds_runtime_ctx_t* ctx) {
    return rgds_core_subsystem_register(ctx);
}
