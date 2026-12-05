#include "rgds_runtime.h"
#include "rgds_port_hooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct rgds_resource_entry_s {
    const char* tag;
    void* resource;
    rgds_resource_cleanup_fn cleanup;
    void* owner_ctx;
} rgds_resource_entry_t;

typedef struct rgds_subsys_slot_s {
    int registered;
    int initialized;
    rgds_subsystem_desc_t desc;
} rgds_subsys_slot_t;

struct rgds_runtime_ctx_s {
    rgds_lifecycle_state_t state;
    rgds_lifecycle_state_t pre_suspend_state;
    rgds_status_t last_error;
    char last_error_detail[128];

    int has_game;
    rgds_game_descriptor_t game;

    rgds_subsys_slot_t subsystems[RGDS_SUBSYS_COUNT];
    rgds_subsystem_id_t init_order[RGDS_SUBSYS_COUNT];
    uint32_t init_count;

    rgds_resource_entry_t resources[RGDS_RUNTIME_MAX_RESOURCES];
    size_t resource_count;

    int has_hooks;
    rgds_port_hooks_t hooks;
};

static rgds_runtime_ctx_t* g_active_runtime = NULL;

static void rgds_clear_hooks(rgds_runtime_ctx_t* ctx) {
    ctx->hooks = (rgds_port_hooks_t){0};
    ctx->has_hooks = 0;
}

static rgds_status_t rgds_fault_status(const rgds_runtime_ctx_t* ctx) {
    return ctx->last_error != RGDS_OK ? ctx->last_error : RGDS_ERR_GAME_FAULT;
}

static void rgds_copy_detail(char* dst, size_t dst_size, const char* src) {
    if (dst == NULL || dst_size == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1u;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void rgds_cleanup_resources_lifo(rgds_runtime_ctx_t* ctx) {
    while (ctx->resource_count > 0u) {
        size_t idx = ctx->resource_count - 1u;
        rgds_resource_entry_t entry = ctx->resources[idx];
        ctx->resources[idx] = (rgds_resource_entry_t){0};
        ctx->resource_count = idx;
        if (entry.cleanup != NULL) {
            entry.cleanup(entry.resource, entry.owner_ctx);
        }
    }
}

static void rgds_rollback_subsystems(rgds_runtime_ctx_t* ctx, uint32_t upto_count) {
    for (uint32_t i = upto_count; i > 0u; --i) {
        rgds_subsystem_id_t id = ctx->init_order[i - 1u];
        rgds_subsys_slot_t* slot = &ctx->subsystems[id];
        if (slot->initialized) {
            if (slot->desc.shutdown != NULL) {
                slot->desc.shutdown(slot->desc.impl_ctx, ctx);
            }
            slot->initialized = 0;
        }
    }
    ctx->init_count = 0u;
}

static rgds_status_t rgds_validate_abi_version(uint32_t version) {
    uint32_t maj = RGDS_RUNTIME_ABI_VERSION_GET_MAJOR(version);
    uint32_t min = RGDS_RUNTIME_ABI_VERSION_GET_MINOR(version);
    if (maj != RGDS_RUNTIME_ABI_VERSION_MAJOR || min > RGDS_RUNTIME_ABI_VERSION_MINOR) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    return RGDS_OK;
}

static rgds_status_t rgds_validate_game_descriptor(const rgds_game_descriptor_t* game) {
    if (game == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (game->magic != RGDS_GAME_DESCRIPTOR_MAGIC) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (game->struct_size != sizeof(rgds_game_descriptor_t)) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (rgds_validate_abi_version(game->abi_version) != RGDS_OK) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (game->title_id == NULL || game->title_id[0] == '\0' || game->main_entry == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    return RGDS_OK;
}

static rgds_status_t rgds_dfs_topo(
    rgds_runtime_ctx_t* ctx,
    rgds_subsystem_id_t id,
    uint8_t color[RGDS_SUBSYS_COUNT]) {
    if (id < 0 || id >= RGDS_SUBSYS_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!ctx->subsystems[id].registered) {
        rgds_runtime_set_error(ctx, RGDS_ERR_SUBSYSTEM_FAIL, "missing subsystem dependency");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if (color[id] == 1u) {
        rgds_runtime_set_error(ctx, RGDS_ERR_DEPENDENCY_CYCLE, "subsystem dependency cycle detected");
        return RGDS_ERR_DEPENDENCY_CYCLE;
    }
    if (color[id] == 2u) {
        return RGDS_OK;
    }

    color[id] = 1u;
    const rgds_subsystem_desc_t* desc = &ctx->subsystems[id].desc;
    for (uint32_t i = 0u; i < desc->dep_count; ++i) {
        rgds_status_t st = rgds_dfs_topo(ctx, desc->deps[i], color);
        if (st != RGDS_OK) {
            return st;
        }
    }
    color[id] = 2u;
    ctx->init_order[ctx->init_count++] = id;
    return RGDS_OK;
}

rgds_runtime_ctx_t* rgds_runtime_create(void) {
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)calloc(1u, sizeof(rgds_runtime_ctx_t));
    if (ctx == NULL) {
        return NULL;
    }
    ctx->state = RGDS_STATE_UNINITIALIZED;
    ctx->pre_suspend_state = RGDS_STATE_UNINITIALIZED;
    ctx->last_error = RGDS_OK;
    return ctx;
}

void rgds_runtime_destroy(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    if (ctx->state == RGDS_STATE_INITIALIZING || ctx->state == RGDS_STATE_SHUTTING_DOWN) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "cannot destroy runtime during lifecycle callback");
        return;
    }
    if (ctx->state == RGDS_STATE_READY ||
        ctx->state == RGDS_STATE_RUNNING ||
        ctx->state == RGDS_STATE_SUSPENDED ||
        ctx->state == RGDS_STATE_FAULTED) {
        (void)rgds_runtime_shutdown(ctx);
    } else {
        ctx->state = RGDS_STATE_SHUTTING_DOWN;
        rgds_rollback_subsystems(ctx, ctx->init_count);
        rgds_cleanup_resources_lifo(ctx);
        rgds_clear_hooks(ctx);
    }
    if (g_active_runtime == ctx) {
        g_active_runtime = NULL;
    }
    free(ctx);
}

rgds_status_t rgds_runtime_register_subsystem(rgds_runtime_ctx_t* ctx, const rgds_subsystem_desc_t* desc) {
    if (ctx == NULL || desc == NULL) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "null subsystem descriptor");
        }
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state != RGDS_STATE_UNINITIALIZED) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "cannot register subsystem after init");
        return RGDS_ERR_BAD_STATE;
    }
    if (desc->struct_size != sizeof(rgds_subsystem_desc_t) ||
        rgds_validate_abi_version(desc->abi_version) != RGDS_OK) {
        rgds_runtime_set_error(ctx, RGDS_ERR_ABI_MISMATCH, "subsystem ABI mismatch");
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (desc->id < 0 || desc->id >= RGDS_SUBSYS_COUNT ||
        desc->name == NULL || desc->name[0] == '\0' ||
        desc->dep_count > RGDS_SUBSYS_COUNT) {
        rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "invalid subsystem descriptor fields");
        return RGDS_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0u; i < desc->dep_count; ++i) {
        if (desc->deps[i] < 0 || desc->deps[i] >= RGDS_SUBSYS_COUNT) {
            rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "invalid subsystem dependency id");
            return RGDS_ERR_INVALID_ARG;
        }
    }
    if (ctx->subsystems[desc->id].registered) {
        rgds_runtime_set_error(ctx, RGDS_ERR_ALREADY_INIT, "subsystem already registered");
        return RGDS_ERR_ALREADY_INIT;
    }

    ctx->subsystems[desc->id].registered = 1;
    ctx->subsystems[desc->id].initialized = 0;
    ctx->subsystems[desc->id].desc = *desc;
    return RGDS_OK;
}

const void* rgds_runtime_get_vtable(const rgds_runtime_ctx_t* ctx, rgds_subsystem_id_t id) {
    if (ctx == NULL || id < 0 || id >= RGDS_SUBSYS_COUNT) {
        return NULL;
    }
    if (!ctx->subsystems[id].registered || !ctx->subsystems[id].initialized) {
        return NULL;
    }
    return ctx->subsystems[id].desc.vtable;
}

rgds_status_t rgds_runtime_register_resource(
    rgds_runtime_ctx_t* ctx,
    const char* tag,
    void* resource,
    rgds_resource_cleanup_fn cleanup,
    void* owner_ctx) {
    if (ctx == NULL || cleanup == NULL || resource == NULL) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "null resource or cleanup callback");
        }
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state == RGDS_STATE_STOPPED || ctx->state == RGDS_STATE_SHUTTING_DOWN) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "cannot register resource during/after shutdown");
        return RGDS_ERR_BAD_STATE;
    }
    if (ctx->resource_count >= RGDS_RUNTIME_MAX_RESOURCES) {
        rgds_runtime_set_error(ctx, RGDS_ERR_RESOURCE_LIMIT, "resource registry full");
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    /* release_resource is keyed by address; duplicate ownership is ambiguous
     * and would invoke a destructor twice. */
    for (size_t i = 0; i < ctx->resource_count; ++i) {
        if (ctx->resources[i].resource == resource) {
            rgds_runtime_set_error(ctx, RGDS_ERR_ALREADY_INIT, "resource already registered");
            return RGDS_ERR_ALREADY_INIT;
        }
    }
    rgds_resource_entry_t* slot = &ctx->resources[ctx->resource_count++];
    slot->tag = tag;
    slot->resource = resource;
    slot->cleanup = cleanup;
    slot->owner_ctx = owner_ctx;
    return RGDS_OK;
}

rgds_status_t rgds_runtime_release_resource(rgds_runtime_ctx_t* ctx, void* resource) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    for (size_t i = ctx->resource_count; i > 0u; --i) {
        size_t idx = i - 1u;
        if (ctx->resources[idx].resource == resource) {
            rgds_resource_entry_t entry = ctx->resources[idx];
            for (size_t j = idx; j + 1u < ctx->resource_count; ++j) {
                ctx->resources[j] = ctx->resources[j + 1u];
            }
            ctx->resource_count--;
            ctx->resources[ctx->resource_count] = (rgds_resource_entry_t){0};
            if (entry.cleanup != NULL) {
                entry.cleanup(entry.resource, entry.owner_ctx);
            }
            return RGDS_OK;
        }
    }
    rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "resource not found");
    return RGDS_ERR_INVALID_ARG;
}

size_t rgds_runtime_resource_count(const rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return 0u;
    }
    return ctx->resource_count;
}

rgds_status_t rgds_runtime_init(rgds_runtime_ctx_t* ctx, const rgds_game_descriptor_t* game) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state != RGDS_STATE_UNINITIALIZED) {
        if (ctx->state == RGDS_STATE_INITIALIZING ||
            ctx->state == RGDS_STATE_READY ||
            ctx->state == RGDS_STATE_RUNNING ||
            ctx->state == RGDS_STATE_SUSPENDED) {
            rgds_runtime_set_error(ctx, RGDS_ERR_ALREADY_INIT, "runtime already initialized");
            return RGDS_ERR_ALREADY_INIT;
        }
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "runtime cannot initialize from current state");
        return RGDS_ERR_BAD_STATE;
    }

    rgds_status_t st = rgds_validate_game_descriptor(game);
    if (st != RGDS_OK) {
        rgds_runtime_set_error(ctx, st, st == RGDS_ERR_ABI_MISMATCH ? "game descriptor ABI mismatch" : "invalid game descriptor");
        return st;
    }

    ctx->state = RGDS_STATE_INITIALIZING;
    ctx->game = *game;
    ctx->has_game = 1;
    ctx->init_count = 0u;

    uint8_t color[RGDS_SUBSYS_COUNT] = {0};
    for (int i = 0; i < RGDS_SUBSYS_COUNT; ++i) {
        if (ctx->subsystems[i].registered && color[i] == 0u) {
            st = rgds_dfs_topo(ctx, (rgds_subsystem_id_t)i, color);
            if (st != RGDS_OK) {
                ctx->state = RGDS_STATE_SHUTTING_DOWN;
                rgds_cleanup_resources_lifo(ctx);
                rgds_clear_hooks(ctx);
                ctx->init_count = 0u;
                ctx->has_game = 0;
                ctx->game = (rgds_game_descriptor_t){0};
                ctx->state = RGDS_STATE_UNINITIALIZED;
                return st;
            }
        }
    }

    for (uint32_t i = 0u; i < ctx->init_count; ++i) {
        rgds_subsystem_id_t id = ctx->init_order[i];
        rgds_subsys_slot_t* slot = &ctx->subsystems[id];
        if (slot->desc.init != NULL) {
            st = slot->desc.init(slot->desc.impl_ctx, ctx);
            if (st != RGDS_OK || ctx->state == RGDS_STATE_FAULTED) {
                /* A successful callback which explicitly faults the runtime
                 * still owns initialized resources and must be shut down. */
                const uint32_t done = i + (st == RGDS_OK ? 1u : 0u);
                if (st == RGDS_OK) {
                    slot->initialized = 1;
                    st = rgds_fault_status(ctx);
                }
                ctx->state = RGDS_STATE_SHUTTING_DOWN;
                rgds_rollback_subsystems(ctx, done);
                rgds_cleanup_resources_lifo(ctx);
                rgds_clear_hooks(ctx);
                ctx->has_game = 0;
                ctx->game = (rgds_game_descriptor_t){0};
                ctx->state = RGDS_STATE_UNINITIALIZED;
                rgds_runtime_set_error(ctx, st, "subsystem init failed; rolled back");
                return st;
            }
        }
        slot->initialized = 1;
    }

    ctx->state = RGDS_STATE_READY;
    ctx->last_error = RGDS_OK;
    ctx->last_error_detail[0] = '\0';
    return RGDS_OK;
}

rgds_status_t rgds_runtime_run(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state != RGDS_STATE_READY) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "runtime must be READY to run");
        return RGDS_ERR_BAD_STATE;
    }
    if (!ctx->has_game || ctx->game.main_entry == NULL) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "no valid game entry");
        return RGDS_ERR_BAD_STATE;
    }

    ctx->state = RGDS_STATE_RUNNING;

    if (ctx->game.pre_main != NULL) {
        rgds_status_t st = ctx->game.pre_main(ctx->game.user_ctx);
        if (st != RGDS_OK) {
            rgds_runtime_fault(ctx, st, "game pre_main failed");
            return st;
        }
    }

    if (ctx->state == RGDS_STATE_FAULTED) {
        return rgds_fault_status(ctx);
    }
    ctx->game.main_entry(ctx->game.main_arg);

    if (ctx->state == RGDS_STATE_FAULTED) {
        return rgds_fault_status(ctx);
    }

    if (ctx->game.post_main != NULL) {
        rgds_status_t st = ctx->game.post_main(ctx->game.user_ctx);
        if (st != RGDS_OK) {
            rgds_runtime_fault(ctx, st, "game post_main failed");
            return st;
        }
    }

    if (ctx->state == RGDS_STATE_FAULTED) {
        return rgds_fault_status(ctx);
    }
    if (ctx->state == RGDS_STATE_RUNNING) {
        ctx->state = RGDS_STATE_READY;
    }
    return RGDS_OK;
}

rgds_status_t rgds_runtime_suspend(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state != RGDS_STATE_READY && ctx->state != RGDS_STATE_RUNNING) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "runtime cannot suspend from current state");
        return RGDS_ERR_BAD_STATE;
    }

    ctx->pre_suspend_state = ctx->state;

    for (uint32_t i = ctx->init_count; i > 0u; --i) {
        rgds_subsystem_id_t id = ctx->init_order[i - 1u];
        rgds_subsys_slot_t* slot = &ctx->subsystems[id];
        if (slot->initialized && slot->desc.suspend != NULL) {
            rgds_status_t st = slot->desc.suspend(slot->desc.impl_ctx, ctx);
            if (st != RGDS_OK) {
                rgds_runtime_fault(ctx, st, "subsystem suspend failed");
                return st;
            }
            if (ctx->state == RGDS_STATE_FAULTED) {
                return rgds_fault_status(ctx);
            }
        }
    }

    if (ctx->has_game && ctx->game.on_suspend != NULL) {
        rgds_status_t st = ctx->game.on_suspend(ctx->game.user_ctx);
        if (st != RGDS_OK) {
            rgds_runtime_fault(ctx, st, "game on_suspend failed");
            return st;
        }
        if (ctx->state == RGDS_STATE_FAULTED) {
            return rgds_fault_status(ctx);
        }
    }

    ctx->state = RGDS_STATE_SUSPENDED;
    return RGDS_OK;
}

rgds_status_t rgds_runtime_resume(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state != RGDS_STATE_SUSPENDED) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "runtime is not suspended");
        return RGDS_ERR_BAD_STATE;
    }

    for (uint32_t i = 0u; i < ctx->init_count; ++i) {
        rgds_subsystem_id_t id = ctx->init_order[i];
        rgds_subsys_slot_t* slot = &ctx->subsystems[id];
        if (slot->initialized && slot->desc.resume != NULL) {
            rgds_status_t st = slot->desc.resume(slot->desc.impl_ctx, ctx);
            if (st != RGDS_OK) {
                rgds_runtime_fault(ctx, st, "subsystem resume failed");
                return st;
            }
            if (ctx->state == RGDS_STATE_FAULTED) {
                return rgds_fault_status(ctx);
            }
        }
    }

    if (ctx->has_game && ctx->game.on_resume != NULL) {
        rgds_status_t st = ctx->game.on_resume(ctx->game.user_ctx);
        if (st != RGDS_OK) {
            rgds_runtime_fault(ctx, st, "game on_resume failed");
            return st;
        }
        if (ctx->state == RGDS_STATE_FAULTED) {
            return rgds_fault_status(ctx);
        }
    }

    ctx->state = (ctx->pre_suspend_state == RGDS_STATE_RUNNING) ? RGDS_STATE_RUNNING : RGDS_STATE_READY;
    return RGDS_OK;
}

rgds_status_t rgds_runtime_shutdown(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->state != RGDS_STATE_READY &&
        ctx->state != RGDS_STATE_RUNNING &&
        ctx->state != RGDS_STATE_SUSPENDED &&
        ctx->state != RGDS_STATE_FAULTED) {
        rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "runtime cannot shutdown from current state");
        return RGDS_ERR_BAD_STATE;
    }

    ctx->state = RGDS_STATE_SHUTTING_DOWN;

    if (ctx->has_game && ctx->game.on_shutdown != NULL) {
        ctx->game.on_shutdown(ctx->game.user_ctx);
    }

    rgds_rollback_subsystems(ctx, ctx->init_count);
    rgds_cleanup_resources_lifo(ctx);
    rgds_clear_hooks(ctx);

    ctx->has_game = 0;
    ctx->game = (rgds_game_descriptor_t){0};
    ctx->state = RGDS_STATE_STOPPED;
    return RGDS_OK;
}

void rgds_runtime_fault(rgds_runtime_ctx_t* ctx, rgds_status_t reason, const char* detail) {
    if (ctx == NULL) {
        return;
    }
    if (ctx->state != RGDS_STATE_SHUTTING_DOWN && ctx->state != RGDS_STATE_STOPPED) {
        ctx->state = RGDS_STATE_FAULTED;
    }
    ctx->last_error = (reason == RGDS_OK) ? RGDS_ERR_GAME_FAULT : reason;
    rgds_copy_detail(ctx->last_error_detail, sizeof(ctx->last_error_detail), detail);
}

rgds_lifecycle_state_t rgds_runtime_state(const rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_STATE_UNINITIALIZED;
    }
    return ctx->state;
}

rgds_status_t rgds_runtime_last_error(const rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    return ctx->last_error;
}

const char* rgds_runtime_last_error_detail(const rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return "";
    }
    return ctx->last_error_detail;
}

void rgds_runtime_set_error(rgds_runtime_ctx_t* ctx, rgds_status_t err, const char* detail) {
    if (ctx == NULL) {
        return;
    }
    ctx->last_error = err;
    rgds_copy_detail(ctx->last_error_detail, sizeof(ctx->last_error_detail), detail);
}

const char* rgds_status_str(rgds_status_t status) {
    switch (status) {
        case RGDS_OK: return "RGDS_OK";
        case RGDS_ERR_INVALID_ARG: return "RGDS_ERR_INVALID_ARG";
        case RGDS_ERR_ABI_MISMATCH: return "RGDS_ERR_ABI_MISMATCH";
        case RGDS_ERR_BAD_STATE: return "RGDS_ERR_BAD_STATE";
        case RGDS_ERR_ALREADY_INIT: return "RGDS_ERR_ALREADY_INIT";
        case RGDS_ERR_SUBSYSTEM_FAIL: return "RGDS_ERR_SUBSYSTEM_FAIL";
        case RGDS_ERR_DEPENDENCY_CYCLE: return "RGDS_ERR_DEPENDENCY_CYCLE";
        case RGDS_ERR_RESOURCE_LIMIT: return "RGDS_ERR_RESOURCE_LIMIT";
        case RGDS_ERR_OOM: return "RGDS_ERR_OOM";
        case RGDS_ERR_UNIMPLEMENTED: return "RGDS_ERR_UNIMPLEMENTED";
        case RGDS_ERR_GAME_FAULT: return "RGDS_ERR_GAME_FAULT";
        default: return "RGDS_ERR_UNKNOWN";
    }
}

const char* rgds_state_str(rgds_lifecycle_state_t state) {
    switch (state) {
        case RGDS_STATE_UNINITIALIZED: return "UNINITIALIZED";
        case RGDS_STATE_INITIALIZING: return "INITIALIZING";
        case RGDS_STATE_READY: return "READY";
        case RGDS_STATE_RUNNING: return "RUNNING";
        case RGDS_STATE_SUSPENDED: return "SUSPENDED";
        case RGDS_STATE_SHUTTING_DOWN: return "SHUTTING_DOWN";
        case RGDS_STATE_STOPPED: return "STOPPED";
        case RGDS_STATE_FAULTED: return "FAULTED";
        default: return "UNKNOWN";
    }
}

rgds_runtime_ctx_t* rgds_runtime_active(void) {
    return g_active_runtime;
}

void rgds_runtime_set_active(rgds_runtime_ctx_t* ctx) {
    g_active_runtime = ctx;
}

rgds_status_t rgds_runtime_bind_hooks(rgds_runtime_ctx_t* ctx, const rgds_port_hooks_t* hooks) {
    if (ctx == NULL || hooks == NULL) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "null hooks table");
        }
        return RGDS_ERR_INVALID_ARG;
    }
    if (hooks->struct_size != sizeof(rgds_port_hooks_t) ||
        rgds_validate_abi_version(hooks->abi_version) != RGDS_OK) {
        rgds_runtime_set_error(ctx, RGDS_ERR_ABI_MISMATCH, "hooks table ABI mismatch");
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (ctx->state == RGDS_STATE_STOPPED) {
        return RGDS_ERR_BAD_STATE;
    }
    ctx->hooks = *hooks;
    ctx->has_hooks = 1;
    return RGDS_OK;
}

rgds_status_t rgds_runtime_get_hooks(const rgds_runtime_ctx_t* ctx, rgds_port_hooks_t* out_hooks) {
    if (ctx == NULL || out_hooks == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!ctx->has_hooks) {
        return RGDS_ERR_UNIMPLEMENTED;
    }
    *out_hooks = ctx->hooks;
    return RGDS_OK;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak))
#endif
rgds_status_t rgds_runtime_register_builtin_subsystems(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    return RGDS_OK;
}

int rgds_runtime_main(int argc, char** argv, const rgds_game_descriptor_t* game) {
    (void)argc;
    (void)argv;

    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    if (ctx == NULL) {
        fprintf(stderr, "[rgds-runtime] OOM creating runtime context\n");
        return 1;
    }

    rgds_runtime_ctx_t* prev_active = rgds_runtime_active();
    rgds_runtime_set_active(ctx);

    rgds_status_t reg_st = rgds_runtime_register_builtin_subsystems(ctx);
    if (reg_st != RGDS_OK) {
        fprintf(stderr, "[rgds-runtime] builtin subsystem registration failed: %s\n",
                rgds_status_str(reg_st));
        rgds_runtime_set_active(prev_active);
        rgds_runtime_destroy(ctx);
        return 2;
    }

    rgds_status_t st = rgds_runtime_init(ctx, game);
    if (st != RGDS_OK) {
        fprintf(stderr, "[rgds-runtime] init failed: %s (%s)\n",
                rgds_status_str(st), rgds_runtime_last_error_detail(ctx));
        rgds_runtime_set_active(prev_active);
        rgds_runtime_destroy(ctx);
        return 2;
    }

    rgds_status_t run_st = rgds_runtime_run(ctx);
    rgds_status_t shut_st = rgds_runtime_shutdown(ctx);

    if (run_st != RGDS_OK) {
        fprintf(stderr, "[rgds-runtime] run failed: %s (%s)\n",
                rgds_status_str(run_st), rgds_runtime_last_error_detail(ctx));
    }

    rgds_runtime_set_active(prev_active);
    rgds_runtime_destroy(ctx);

    if (run_st != RGDS_OK || shut_st != RGDS_OK) {
        return 3;
    }
    return 0;
}
