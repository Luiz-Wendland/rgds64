#include "rgds_runtime.h"
#include "rgds_port_hooks.h"
#include <assert.h>
#include <stdio.h>

static unsigned main_calls, cleanups, shutdowns;
static void main_entry(void* arg) { (void)arg; ++main_calls; }
static s32 rate(u32 hz) { return (s32)hz; }
static void cleanup(void* resource, void* owner) {
    (void)resource;
    ++cleanups;
    assert(rgds_runtime_register_resource(owner, "late", resource, cleanup, owner) == RGDS_ERR_BAD_STATE);
}
static rgds_status_t fault_ok(void* ctx) {
    rgds_runtime_fault(ctx, RGDS_ERR_GAME_FAULT, "callback fault");
    return RGDS_OK;
}
static rgds_status_t init_fault(void* mode, void* ctx) {
    rgds_port_hooks_t hooks = {.abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = sizeof(hooks), .audio_set_rate = rate};
    assert(rgds_runtime_bind_hooks(ctx, &hooks) == RGDS_OK);
    if (mode != NULL) return fault_ok(ctx);
    return RGDS_ERR_SUBSYSTEM_FAIL;
}
static void shutdown_cb(void* impl, void* ctx) {
    (void)impl; (void)ctx; ++shutdowns;
}
static rgds_status_t transition_fault(void* impl, void* ctx) {
    (void)impl;
    return fault_ok(ctx);
}
static rgds_game_descriptor_t game(rgds_runtime_ctx_t* ctx) {
    return (rgds_game_descriptor_t){.magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(rgds_game_descriptor_t), .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .title_id = "fixture", .main_entry = main_entry, .user_ctx = ctx};
}
static rgds_subsystem_desc_t desc(void) {
    return (rgds_subsystem_desc_t){.id = RGDS_SUBSYS_CORE, .name = "fixture",
        .abi_version = RGDS_RUNTIME_ABI_VERSION, .struct_size = sizeof(rgds_subsystem_desc_t),
        .shutdown = shutdown_cb};
}
int main(void) {
    rgds_port_hooks_t hooks;
    for (unsigned mode = 0; mode < 2; ++mode) {
        rgds_runtime_ctx_t* ctx = rgds_runtime_create();
        assert(ctx);
        rgds_subsystem_desc_t d = desc();
        d.init = init_fault;
        d.impl_ctx = mode ? ctx : NULL;
        rgds_game_descriptor_t g = game(ctx);
        int resource = 0;
        assert(rgds_runtime_register_resource(ctx, "owned", &resource, cleanup, ctx) == RGDS_OK);
        assert(rgds_runtime_register_resource(ctx, "duplicate", &resource, cleanup, ctx) == RGDS_ERR_ALREADY_INIT);
        assert(rgds_runtime_register_subsystem(ctx, &d) == RGDS_OK);
        assert(rgds_runtime_init(ctx, &g) == (mode ? RGDS_ERR_GAME_FAULT : RGDS_ERR_SUBSYSTEM_FAIL));
        assert(rgds_runtime_state(ctx) == RGDS_STATE_UNINITIALIZED);
        assert(rgds_runtime_get_hooks(ctx, &hooks) == RGDS_ERR_UNIMPLEMENTED);
        assert(rgds_runtime_resource_count(ctx) == 0);
        rgds_runtime_destroy(ctx);
    }
    assert(cleanups == 2 && shutdowns == 1);
    for (unsigned mode = 0; mode < 4; ++mode) {
        rgds_runtime_ctx_t* ctx = rgds_runtime_create();
        rgds_game_descriptor_t g = game(ctx);
        rgds_subsystem_desc_t d = desc();
        if (mode == 0) g.pre_main = fault_ok;
        if (mode == 1) g.post_main = fault_ok;
        if (mode == 2) d.suspend = transition_fault;
        if (mode == 3) d.resume = transition_fault;
        assert(rgds_runtime_register_subsystem(ctx, &d) == RGDS_OK);
        assert(rgds_runtime_init(ctx, &g) == RGDS_OK);
        hooks = (rgds_port_hooks_t){.abi_version = RGDS_RUNTIME_ABI_VERSION,
            .struct_size = sizeof(hooks), .audio_set_rate = rate};
        assert(rgds_runtime_bind_hooks(ctx, &hooks) == RGDS_OK);
        if (mode < 2) assert(rgds_runtime_run(ctx) == RGDS_ERR_GAME_FAULT);
        if (mode == 2) assert(rgds_runtime_suspend(ctx) == RGDS_ERR_GAME_FAULT);
        if (mode == 3) {
            assert(rgds_runtime_suspend(ctx) == RGDS_OK);
            assert(rgds_runtime_resume(ctx) == RGDS_ERR_GAME_FAULT);
        }
        assert(rgds_runtime_state(ctx) == RGDS_STATE_FAULTED);
        assert(rgds_runtime_shutdown(ctx) == RGDS_OK);
        assert(rgds_runtime_get_hooks(ctx, &hooks) == RGDS_ERR_UNIMPLEMENTED);
        assert(rgds_runtime_bind_hooks(ctx, &hooks) == RGDS_ERR_BAD_STATE);
        rgds_runtime_fault(ctx, RGDS_ERR_GAME_FAULT, "late fault");
        assert(rgds_runtime_state(ctx) == RGDS_STATE_STOPPED);
        rgds_runtime_destroy(ctx);
    }
    assert(main_calls == 1);
    puts("PASS: lifecycle faults, stale hooks, rollback and resource ownership");
    return 0;
}
