#include "rgds_port_hooks.h"
#include "rgds_runtime.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

extern int rgds_crt_run_with_descriptor(int argc, char** argv, const rgds_game_descriptor_t* desc);

typedef struct test_trace_s {
    char events[64][32];
    size_t count;
} test_trace_t;

static void trace_push(test_trace_t* t, const char* ev) {
    assert(t->count < 64u);
    snprintf(t->events[t->count++], sizeof(t->events[0]), "%s", ev);
}

static void test_resource_cleanup(void* resource, void* owner_ctx) {
    test_trace_t* t = (test_trace_t*)owner_ctx;
    const char* name = (const char*)resource;
    trace_push(t, name);
}

static void count_resource_cleanup(void* resource, void* owner_ctx) {
    (void)resource;
    size_t* count = (size_t*)owner_ctx;
    (*count)++;
}

/* Donor-style Main(void* arg) */
static int g_donor_main_calls = 0;
static void* g_donor_main_arg = NULL;

static void donor_Main(void* arg) {
    g_donor_main_calls++;
    g_donor_main_arg = arg;
    if (arg != NULL) {
        trace_push((test_trace_t*)arg, "donor_Main");
    }
}

static rgds_status_t game_pre_main(void* user_ctx) {
    trace_push((test_trace_t*)user_ctx, "pre_main");
    return RGDS_OK;
}

static rgds_status_t game_post_main(void* user_ctx) {
    trace_push((test_trace_t*)user_ctx, "post_main");
    return RGDS_OK;
}

static rgds_status_t game_on_suspend(void* user_ctx) {
    trace_push((test_trace_t*)user_ctx, "on_suspend");
    return RGDS_OK;
}

static rgds_status_t game_on_resume(void* user_ctx) {
    trace_push((test_trace_t*)user_ctx, "on_resume");
    return RGDS_OK;
}

static void game_on_shutdown(void* user_ctx) {
    trace_push((test_trace_t*)user_ctx, "on_shutdown");
}

static rgds_status_t subsys_core_init(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "core_init");
    return RGDS_OK;
}

static void subsys_core_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "core_shutdown");
}

static rgds_status_t subsys_core_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "core_suspend");
    return RGDS_OK;
}

static rgds_status_t subsys_core_resume(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "core_resume");
    return RGDS_OK;
}

static rgds_status_t subsys_video_init(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "video_init");
    return RGDS_OK;
}

static void subsys_video_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "video_shutdown");
}

static rgds_status_t subsys_video_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "video_suspend");
    return RGDS_OK;
}

static rgds_status_t subsys_video_resume(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "video_resume");
    return RGDS_OK;
}

static rgds_status_t subsys_fail_init(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "fail_init");
    return RGDS_ERR_SUBSYSTEM_FAIL;
}

static void subsys_fail_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    trace_push((test_trace_t*)impl_ctx, "fail_shutdown_SHOULD_NOT_RUN");
}

static rgds_game_descriptor_t make_valid_game(test_trace_t* trace) {
    rgds_game_descriptor_t g = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = (uint32_t)sizeof(rgds_game_descriptor_t),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_USES_FLASHRAM,
        .title_id = "mm",
        .title_name = "Majora's Mask",
        .main_entry = donor_Main,
        .main_arg = trace,
        .pre_main = game_pre_main,
        .post_main = game_post_main,
        .on_suspend = game_on_suspend,
        .on_resume = game_on_resume,
        .on_shutdown = game_on_shutdown,
        .user_ctx = trace,
    };
    return g;
}

static void test_positive_lifecycle_and_crt(void) {
    test_trace_t trace = {0};
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_UNINITIALIZED);

    /* Register VIDEO depending on CORE, in reverse order to test DAG topological sort */
    rgds_subsystem_desc_t video = {
        .id = RGDS_SUBSYS_VIDEO,
        .name = "video",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 1u,
        .deps = {RGDS_SUBSYS_CORE},
        .init = subsys_video_init,
        .shutdown = subsys_video_shutdown,
        .suspend = subsys_video_suspend,
        .resume = subsys_video_resume,
        .impl_ctx = &trace,
        .vtable = NULL,
    };
    rgds_subsystem_desc_t core = {
        .id = RGDS_SUBSYS_CORE,
        .name = "core",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 0u,
        .init = subsys_core_init,
        .shutdown = subsys_core_shutdown,
        .suspend = subsys_core_suspend,
        .resume = subsys_core_resume,
        .impl_ctx = &trace,
        .vtable = NULL,
    };
    assert(rgds_runtime_register_subsystem(ctx, &video) == RGDS_OK);
    assert(rgds_runtime_register_subsystem(ctx, &core) == RGDS_OK);

    assert(rgds_runtime_register_resource(ctx, "r1", "res_1", test_resource_cleanup, &trace) == RGDS_OK);
    assert(rgds_runtime_register_resource(ctx, "r2", "res_2", test_resource_cleanup, &trace) == RGDS_OK);

    rgds_game_descriptor_t game = make_valid_game(&trace);
    assert(rgds_runtime_init(ctx, &game) == RGDS_OK);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_READY);

    assert(rgds_runtime_run(ctx) == RGDS_OK);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_READY);

    assert(rgds_runtime_suspend(ctx) == RGDS_OK);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_SUSPENDED);

    assert(rgds_runtime_resume(ctx) == RGDS_OK);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_READY);

    assert(rgds_runtime_shutdown(ctx) == RGDS_OK);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_STOPPED);
    assert(rgds_runtime_resource_count(ctx) == 0u);

    const char* expected[] = {
        "core_init", "video_init",
        "pre_main", "donor_Main", "post_main",
        "video_suspend", "core_suspend", "on_suspend",
        "core_resume", "video_resume", "on_resume",
        "on_shutdown", "video_shutdown", "core_shutdown",
        "res_2", "res_1"
    };
    size_t expected_count = sizeof(expected) / sizeof(expected[0]);
    assert(trace.count == expected_count);
    for (size_t i = 0; i < expected_count; ++i) {
        assert(strcmp(trace.events[i], expected[i]) == 0);
    }

    rgds_runtime_destroy(ctx);

    /* CRT entry helper test */
    test_trace_t crt_trace = {0};
    rgds_game_descriptor_t crt_game = make_valid_game(&crt_trace);
    g_donor_main_calls = 0;
    assert(rgds_crt_run_with_descriptor(1, NULL, NULL) != 0);
    assert(rgds_crt_run_with_descriptor(1, NULL, &crt_game) == 0);
    assert(g_donor_main_calls == 1);
    assert(g_donor_main_arg == &crt_trace);
}

static void test_abi_and_state_rejections(void) {
    test_trace_t trace = {0};
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);

    /* Invalid state transitions before init */
    assert(rgds_runtime_run(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_runtime_suspend(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_runtime_resume(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_runtime_shutdown(ctx) == RGDS_ERR_BAD_STATE);

    /* ABI mismatch: wrong magic */
    rgds_game_descriptor_t bad_magic = make_valid_game(&trace);
    bad_magic.magic = 0x12345678u;
    assert(rgds_runtime_init(ctx, &bad_magic) == RGDS_ERR_ABI_MISMATCH);
    assert(rgds_runtime_state(ctx) == RGDS_STATE_UNINITIALIZED);

    /* ABI mismatch: wrong struct_size */
    rgds_game_descriptor_t bad_size = make_valid_game(&trace);
    bad_size.struct_size = 16u;
    assert(rgds_runtime_init(ctx, &bad_size) == RGDS_ERR_ABI_MISMATCH);

    /* ABI mismatch: major version mismatch */
    rgds_game_descriptor_t bad_maj = make_valid_game(&trace);
    bad_maj.abi_version = RGDS_RUNTIME_ABI_PACK_VERSION(RGDS_RUNTIME_ABI_VERSION_MAJOR + 1u, 0u, 0u);
    assert(rgds_runtime_init(ctx, &bad_maj) == RGDS_ERR_ABI_MISMATCH);

    /* ABI mismatch: higher minor version */
    rgds_game_descriptor_t bad_min = make_valid_game(&trace);
    bad_min.abi_version = RGDS_RUNTIME_ABI_PACK_VERSION(
        RGDS_RUNTIME_ABI_VERSION_MAJOR, RGDS_RUNTIME_ABI_VERSION_MINOR + 1u, 0u);
    assert(rgds_runtime_init(ctx, &bad_min) == RGDS_ERR_ABI_MISMATCH);

    /* Valid init then double-init rejection */
    rgds_game_descriptor_t valid = make_valid_game(&trace);
    assert(rgds_runtime_init(ctx, &valid) == RGDS_OK);
    assert(rgds_runtime_init(ctx, &valid) == RGDS_ERR_ALREADY_INIT);

    /* Invalid resume when READY */
    assert(rgds_runtime_resume(ctx) == RGDS_ERR_BAD_STATE);

    assert(rgds_runtime_shutdown(ctx) == RGDS_OK);
    /* Init after STOPPED is invalid state */
    assert(rgds_runtime_init(ctx, &valid) == RGDS_ERR_BAD_STATE);

    rgds_runtime_destroy(ctx);
}

static void test_dag_cycle_and_rollback(void) {
    test_trace_t trace = {0};

    /* 1. Dependency cycle: CORE -> VIDEO -> CORE */
    rgds_runtime_ctx_t* cycle_ctx = rgds_runtime_create();
    rgds_subsystem_desc_t c1 = {
        .id = RGDS_SUBSYS_CORE,
        .name = "core",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 1u,
        .deps = {RGDS_SUBSYS_VIDEO},
        .init = subsys_core_init,
        .shutdown = subsys_core_shutdown,
        .impl_ctx = &trace,
    };
    rgds_subsystem_desc_t v1 = {
        .id = RGDS_SUBSYS_VIDEO,
        .name = "video",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 1u,
        .deps = {RGDS_SUBSYS_CORE},
        .init = subsys_video_init,
        .shutdown = subsys_video_shutdown,
        .impl_ctx = &trace,
    };
    assert(rgds_runtime_register_subsystem(cycle_ctx, &c1) == RGDS_OK);
    assert(rgds_runtime_register_subsystem(cycle_ctx, &v1) == RGDS_OK);
    rgds_game_descriptor_t g1 = make_valid_game(&trace);
    assert(rgds_runtime_init(cycle_ctx, &g1) == RGDS_ERR_DEPENDENCY_CYCLE);
    assert(rgds_runtime_state(cycle_ctx) == RGDS_STATE_UNINITIALIZED);
    assert(trace.count == 0u);
    rgds_runtime_destroy(cycle_ctx);

    /* 2. Partial init failure + LIFO rollback of subsystems & resources */
    test_trace_t rb_trace = {0};
    rgds_runtime_ctx_t* rb_ctx = rgds_runtime_create();
    rgds_subsystem_desc_t core_ok = {
        .id = RGDS_SUBSYS_CORE,
        .name = "core",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 0u,
        .init = subsys_core_init,
        .shutdown = subsys_core_shutdown,
        .impl_ctx = &rb_trace,
    };
    rgds_subsystem_desc_t video_ok = {
        .id = RGDS_SUBSYS_VIDEO,
        .name = "video",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 1u,
        .deps = {RGDS_SUBSYS_CORE},
        .init = subsys_video_init,
        .shutdown = subsys_video_shutdown,
        .impl_ctx = &rb_trace,
    };
    rgds_subsystem_desc_t audio_fail = {
        .id = RGDS_SUBSYS_AUDIO,
        .name = "audio",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_subsystem_desc_t),
        .dep_count = 1u,
        .deps = {RGDS_SUBSYS_VIDEO},
        .init = subsys_fail_init,
        .shutdown = subsys_fail_shutdown,
        .impl_ctx = &rb_trace,
    };
    assert(rgds_runtime_register_subsystem(rb_ctx, &core_ok) == RGDS_OK);
    assert(rgds_runtime_register_subsystem(rb_ctx, &video_ok) == RGDS_OK);
    assert(rgds_runtime_register_subsystem(rb_ctx, &audio_fail) == RGDS_OK);
    assert(rgds_runtime_register_resource(rb_ctx, "a", "res_A", test_resource_cleanup, &rb_trace) == RGDS_OK);
    assert(rgds_runtime_register_resource(rb_ctx, "b", "res_B", test_resource_cleanup, &rb_trace) == RGDS_OK);

    rgds_game_descriptor_t g2 = make_valid_game(&rb_trace);
    assert(rgds_runtime_init(rb_ctx, &g2) == RGDS_ERR_SUBSYSTEM_FAIL);
    assert(rgds_runtime_state(rb_ctx) == RGDS_STATE_UNINITIALIZED);
    assert(rgds_runtime_resource_count(rb_ctx) == 0u);

    const char* rb_expected[] = {
        "core_init", "video_init", "fail_init",
        "video_shutdown", "core_shutdown",
        "res_B", "res_A"
    };
    size_t rb_count = sizeof(rb_expected) / sizeof(rb_expected[0]);
    assert(rb_trace.count == rb_count);
    for (size_t i = 0; i < rb_count; ++i) {
        assert(strcmp(rb_trace.events[i], rb_expected[i]) == 0);
    }
    rgds_runtime_destroy(rb_ctx);

    /* 3. Resource limit check */
    rgds_runtime_ctx_t* lim_ctx = rgds_runtime_create();
    size_t cleaned_count = 0u;
    unsigned char resources[RGDS_RUNTIME_MAX_RESOURCES + 1u] = {0};
    for (size_t i = 0; i < RGDS_RUNTIME_MAX_RESOURCES; ++i) {
        assert(rgds_runtime_register_resource(lim_ctx, "x", &resources[i], count_resource_cleanup, &cleaned_count) == RGDS_OK);
    }
    assert(rgds_runtime_register_resource(lim_ctx, "overflow", &resources[RGDS_RUNTIME_MAX_RESOURCES], count_resource_cleanup, &cleaned_count) == RGDS_ERR_RESOURCE_LIMIT);
    rgds_runtime_destroy(lim_ctx);
    assert(cleaned_count == RGDS_RUNTIME_MAX_RESOURCES);
}

static s32 mock_audio_set_rate(u32 rate) {
    return (s32)rate;
}

static void test_fail_closed_hooks(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    rgds_runtime_set_active(ctx);

    u32 frames = 0xDEADBEEFu;
    assert(PortRgds_RunGraphicsTask(NULL) == -1);
    assert(rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);

    assert(PortRgds_RunAudioTask(NULL) == -1);
    assert(PortRgds_SramTransfer(NULL, 0) == -1);
    assert(PortRgds_AudioSetRate(32000u) == -1);
    assert(PortRgds_AudioQueuedFrames(&frames) == -1);
    assert(frames == 0xDEADBEEFu);
    assert(PortRgds_AudioSubmit(NULL, 0u) == -1);
    assert(PortRgds_CurrentThread() == NULL);
    assert(PortRgds_ThreadTransition(1u, NULL, NULL, NULL, NULL, 0, 0) == -1);
    assert(PortRgds_FlashOpen() == -1);
    assert(PortRgds_FlashRead(0u, NULL, 0u) == -1);
    assert(PortRgds_FlashWriteAtomic(0u, NULL, 0u) == -1);
    assert(PortRgds_FlashErase(0u, 0u) == -1);
    assert(rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);

    /* Bind one hook and verify dispatch works while others stay fail-closed */
    rgds_port_hooks_t hooks = {
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = (uint32_t)sizeof(rgds_port_hooks_t),
        .audio_set_rate = mock_audio_set_rate,
    };
    assert(rgds_runtime_bind_hooks(ctx, &hooks) == RGDS_OK);
    assert(PortRgds_AudioSetRate(44100u) == 44100);
    assert(PortRgds_FlashOpen() == -1);
    assert(rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);

    rgds_runtime_destroy(ctx);
}

int main(void) {
    test_positive_lifecycle_and_crt();
    test_abi_and_state_rejections();
    test_dag_cycle_and_rollback();
    test_fail_closed_hooks();
    printf("test_runtime_lifecycle: all tests passed\n");
    return 0;
}
