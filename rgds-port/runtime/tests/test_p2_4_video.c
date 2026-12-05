#include "rgds_core_subsystem.h"
#include "rgds_memory.h"
#include "rgds_port_hooks.h"
#include "rgds_runtime.h"
#include "rgds_video.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

typedef struct n64_vtx_s {
    int16_t x;
    int16_t y;
    int16_t z;
    uint16_t flag;
    int16_t s;
    int16_t t;
    uint8_t rgba[4];
} n64_vtx_t;

static uint32_t pack_othermode_w0(uint8_t op, uint32_t shift, uint32_t len) {
    return ((uint32_t)op << 24) |
           (((32u - shift - len) & 0xFFu) << 8) |
           ((len - 1u) & 0xFFu);
}

static uint32_t pack_vtx_w0(uint32_t n, uint32_t v0) {
    return ((uint32_t)RGDS_GBI_VTX << 24) |
           ((n & 0xFFu) << 12) |
           (((v0 + n) & 0x7Fu) << 1);
}

static uint32_t pack_tri1_w0(uint8_t v0, uint8_t v1, uint8_t v2) {
    return ((uint32_t)RGDS_GBI_TRI1 << 24) |
           (((uint32_t)v0 * 2u) << 16) |
           (((uint32_t)v1 * 2u) << 8) |
           ((uint32_t)v2 * 2u);
}

static uint32_t pack_tri2_half(uint8_t v0, uint8_t v1, uint8_t v2) {
    return (((uint32_t)v0 * 2u) << 16) |
           (((uint32_t)v1 * 2u) << 8) |
           ((uint32_t)v2 * 2u);
}

/* Custom mock backend verifying generic rgds_video_backend_ops_t separation */
typedef struct mock_backend_state_s {
    int attach_calls;
    int detach_calls;
    int present_calls;
    int swap_calls;
    int submit_calls;
    int suspend_calls;
    int resume_calls;
    uint32_t last_present_color_id;
    uint64_t total_vertices;
    int dummy_renderer;
} mock_backend_state_t;

static void* mock_attach(void* user_ctx, int width, int height) {
    (void)width;
    (void)height;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->attach_calls++;
    return &st->dummy_renderer;
}

static void mock_detach(void* user_ctx, void* renderer) {
    (void)renderer;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->detach_calls++;
}

static uint32_t mock_color_create(void* user_ctx, void* renderer, int w, int h) {
    (void)user_ctx; (void)renderer; (void)w; (void)h;
    return 10u;
}

static uint32_t mock_depth_create(void* user_ctx, void* renderer, int w, int h) {
    (void)user_ctx; (void)renderer; (void)w; (void)h;
    return 20u;
}

static int mock_color_delete(void* user_ctx, void* renderer, uint32_t id) {
    (void)user_ctx; (void)renderer;
    return id != 0u;
}

static int mock_depth_delete(void* user_ctx, void* renderer, uint32_t id) {
    (void)user_ctx; (void)renderer;
    return id != 0u;
}

static int mock_bind_target(void* user_ctx, void* renderer, uint32_t c, uint32_t d) {
    (void)user_ctx; (void)renderer; (void)c; (void)d;
    return 1;
}

static int mock_clear_target(void* user_ctx, void* renderer, unsigned mask, const float rgba[4], float depth) {
    (void)user_ctx; (void)renderer; (void)mask; (void)rgba; (void)depth;
    return 1;
}

static int mock_scissor(void* user_ctx, void* renderer, int x, int y, int w, int h) {
    (void)user_ctx; (void)renderer; (void)x; (void)y; (void)w; (void)h;
    return 1;
}

static uint32_t mock_tex_create(void* user_ctx, void* renderer, int w, int h, const void* rgba) {
    (void)user_ctx; (void)renderer; (void)w; (void)h; (void)rgba;
    return 30u;
}

static int mock_tex_delete(void* user_ctx, void* renderer, uint32_t id) {
    (void)user_ctx; (void)renderer;
    return id != 0u;
}

static int mock_submit_batch(
    void* user_ctx,
    void* renderer,
    const rgds_video_draw_state_t* state,
    const rgds_video_material_desc_t* material,
    const rgds_video_vertex_t* vertices,
    size_t count) {
    (void)renderer; (void)state; (void)material; (void)vertices;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->submit_calls++;
    st->total_vertices += count;
    return 1;
}

static int mock_flush(void* user_ctx, void* renderer) {
    (void)user_ctx; (void)renderer;
    return 1;
}

static int mock_present_color(void* user_ctx, void* renderer, uint32_t src, int x, int y, int w, int h, int linear) {
    (void)renderer; (void)x; (void)y; (void)w; (void)h; (void)linear;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->present_calls++;
    st->last_present_color_id = src;
    return 1;
}

static int mock_swap_buffers(void* user_ctx, void* renderer, void* fb) {
    (void)renderer; (void)fb;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->swap_calls++;
    return 1;
}

static int mock_suspend(void* user_ctx, void* renderer) {
    (void)renderer;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->suspend_calls++;
    return 1;
}

static int mock_resume(void* user_ctx, void* renderer) {
    (void)renderer;
    mock_backend_state_t* st = (mock_backend_state_t*)user_ctx;
    st->resume_calls++;
    return 1;
}

static void test_negative_uninit_and_invalid_tasks(void) {
    assert(!rgds_video_is_initialized());

    rgds_gbi_cmd_t dl[1] = {{ ((uint32_t)RGDS_GBI_ENDDL << 24), 0u }};
    OSTask task;
    memset(&task, 0, sizeof(task));
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (uint64_t*)(void*)dl;
    task.t.data_size = sizeof(dl);

    assert(rgds_video_run_graphics_task(&task) == -1);
    assert(rgds_video_swap_buffers(NULL) == RGDS_ERR_BAD_STATE);
    assert(rgds_video_suspend(NULL) == RGDS_ERR_BAD_STATE);
    assert(rgds_video_resume(NULL) == RGDS_ERR_BAD_STATE);

    /* Production without a real adapter must fail, never choose headless. */
    assert(rgds_video_init(NULL) == RGDS_ERR_UNIMPLEMENTED);
    const rgds_video_config_t implicit_headless = { .width = 320, .height = 240 };
    assert(rgds_video_init_with_config(NULL, &implicit_headless) == RGDS_ERR_UNIMPLEMENTED);
    assert(!rgds_video_is_initialized());

    /* Invalid backend ABI rejection */
    rgds_video_backend_ops_t bad_ops = {0};
    rgds_video_config_t bad_cfg = {
        .width = 320,
        .height = 240,
        .backend = &bad_ops,
        .diagnostic_only = 1
    };
    assert(rgds_video_init_with_config(NULL, &bad_cfg) == RGDS_ERR_INVALID_ARG);
    assert(!rgds_video_is_initialized());
}

typedef struct thread_probe_s {
    OSTask* task;
    s32 task_rc;
    rgds_status_t swap_st;
} thread_probe_t;

static void* non_owner_thread_fn(void* arg) {
    thread_probe_t* p = (thread_probe_t*)arg;
    p->task_rc = rgds_video_run_graphics_task(p->task);
    p->swap_st = rgds_video_swap_buffers(NULL);
    return NULL;
}

static void dummy_main_entry(void* arg) {
    (void)arg;
}

static void test_runtime_lifecycle_and_gbi_execution(void) {
    rgds_runtime_ctx_t* rt = rgds_runtime_create();
    assert(rt != NULL);
    rgds_runtime_set_active(rt);

    assert(rgds_core_subsystem_register(rt) == RGDS_OK);
    const rgds_video_config_t diagnostic_cfg = { .diagnostic_only = 1 };
    assert(rgds_video_subsystem_register_config(rt, &diagnostic_cfg) == RGDS_OK);

    rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(game),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .title_id = "TEST_P2_4",
        .title_name = "Video P2.4 Test",
        .main_entry = dummy_main_entry
    };
    assert(rgds_runtime_init(rt, &game) == RGDS_OK);
    assert(rgds_video_is_initialized());
    assert(!rgds_video_is_suspended());

    const rgds_video_vtable_t* vt = (const rgds_video_vtable_t*)rgds_runtime_get_vtable(rt, RGDS_SUBSYS_VIDEO);
    assert(vt != NULL);
    assert(vt->abi_version == RGDS_RUNTIME_ABI_VERSION);
    assert(vt->run_graphics_task != NULL);
    assert(vt->swap_buffers != NULL);

    /* Allocate 32-bit safe vertex buffer from low arena */
    n64_vtx_t* verts = (n64_vtx_t*)rgds_memory_alloc_low_arena(4u * sizeof(n64_vtx_t), 16u);
    assert(verts != NULL);
    assert((uintptr_t)verts >= 0x10000000u && (uintptr_t)verts < 0x80000000u);
    for (int i = 0; i < 4; ++i) {
        verts[i] = (n64_vtx_t){
            .x = (int16_t)(i * 10),
            .y = (int16_t)(i * 20),
            .z = 100,
            .s = (int16_t)(i * 32),
            .t = (int16_t)(i * 32),
            .rgba = { 255u, 128u, 64u, 255u }
        };
    }

    /* Sub-display-list called via G_DL (allocated in 32-bit safe low arena) */
    rgds_gbi_cmd_t* sub_dl = (rgds_gbi_cmd_t*)rgds_memory_alloc_low_arena(2u * sizeof(rgds_gbi_cmd_t), 16u);
    assert(sub_dl != NULL);
    assert((uintptr_t)sub_dl >= 0x10000000u && (uintptr_t)sub_dl < 0x80000000u);
    sub_dl[0] = (rgds_gbi_cmd_t){ pack_tri1_w0(0, 1, 2), 0u };
    sub_dl[1] = (rgds_gbi_cmd_t){ ((uint32_t)RGDS_GBI_ENDDL << 24), 0u };

    /* Main display list exercising targets, scissor, depth, fog, combiner, blender, decal, coverage, TMEM, batching */
    rgds_gbi_cmd_t main_dl[] = {
        { ((uint32_t)RGDS_GBI_SETCIMG << 24) | (2u << 19) | 319u, 0x80100000u },
        { ((uint32_t)RGDS_GBI_SETZIMG << 24), 0x80200000u },
        { ((uint32_t)RGDS_GBI_SETSCISSOR << 24) | (10u << 14) | (20u << 2), (310u << 14) | (220u << 2) },
        { ((uint32_t)RGDS_GBI_GEOMETRYMODE << 24) | 0x00FFFFFFu, RGDS_G_ZBUFFER | RGDS_G_SHADE | RGDS_G_FOG },
        { pack_othermode_w0(RGDS_GBI_SETOTHERMODE_L, 0u, 32u),
          RGDS_OTHERMODE_L_Z_CMP | RGDS_OTHERMODE_L_Z_UPD |
          (RGDS_OTHERMODE_L_ZMODE_DEC << RGDS_OTHERMODE_L_ZMODE_SHIFT) |
          RGDS_OTHERMODE_L_CVG_X_ALPHA | RGDS_OTHERMODE_L_FORCE_BL | 1u },
        { pack_othermode_w0(RGDS_GBI_SETOTHERMODE_H, 0u, 32u),
          (1u << RGDS_OTHERMODE_H_CYCLETIME_SHIFT) | (2u << RGDS_OTHERMODE_H_TEXTFILT_SHIFT) },
        { ((uint32_t)RGDS_GBI_SETFOGCOLOR << 24), 0x112233FFu },
        { ((uint32_t)RGDS_GBI_MOVEWORD << 24) | ((uint32_t)RGDS_G_MW_FOG << 16), 0x0100FF00u },
        { ((uint32_t)RGDS_GBI_SETPRIMCOLOR << 24) | (4u << 8) | 0x80u, 0xAABBCCDDu },
        { ((uint32_t)RGDS_GBI_SETENVCOLOR << 24), 0x44556677u },
        { ((uint32_t)RGDS_GBI_SETBLENDCOLOR << 24), 0x01020340u },
        { ((uint32_t)RGDS_GBI_SETCOMBINE << 24) | 0x00123456u, 0x789ABCDEu },
        { ((uint32_t)RGDS_GBI_SETTIMG << 24) | (2u << 19) | 31u, 0x20001000u },
        { ((uint32_t)RGDS_GBI_SETTILE << 24) | (2u << 19) | (8u << 9), (0u << 24) | (1u << 8) | (5u << 4) },
        { ((uint32_t)RGDS_GBI_LOADTILE << 24), (0u << 24) | (124u << 12) | 124u },
        { ((uint32_t)RGDS_GBI_TEXTURE << 24) | (0u << 8) | 1u, 0xFFFFFFFFu },
        { pack_vtx_w0(4u, 0u), (uint32_t)(uintptr_t)verts },
        /* Two identical-state draws -> merged into one batch, 2nd draw is a shader & texture cache hit */
        { pack_tri1_w0(0, 1, 2), 0u },
        { ((uint32_t)RGDS_GBI_TRI2 << 24) | pack_tri2_half(0, 2, 3), pack_tri2_half(1, 2, 3) },
        /* Change combiner -> forces batch flush & shader cache miss */
        { ((uint32_t)RGDS_GBI_SETCOMBINE << 24) | 0x00ABCDEFu, 0x11223344u },
        { ((uint32_t)RGDS_GBI_DL << 24), (uint32_t)(uintptr_t)sub_dl },
        { ((uint32_t)RGDS_GBI_FILLRECT << 24) | (100u << 14) | (100u << 2), (20u << 14) | (20u << 2) },
        { ((uint32_t)RGDS_GBI_ENDDL << 24), 0u }
    };

    OSTask task;
    memset(&task, 0, sizeof(task));
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (uint64_t*)(void*)main_dl;
    task.t.data_size = sizeof(main_dl);

    /* Execute via PortRgds_RunGraphicsTask hook */
    assert(PortRgds_RunGraphicsTask(&task) == 0);
    assert(rgds_video_swap_buffers(NULL) == RGDS_OK);

    rgds_rdp_state_t rdp = {0};
    assert(rgds_video_get_rdp_state(&rdp) == RGDS_OK);
    assert(rdp.depth_test == true);
    assert(rdp.depth_write == true);
    assert(rdp.fog_enable == true);
    assert(rdp.blend_enable == true);
    assert(rdp.decal_enable == true);
    assert(rdp.coverage_times_alpha == true);
    assert(rdp.alpha_compare == 1u);
    assert(rdp.cycle_type == 1u);
    assert(rdp.text_filt == 2u);
    assert(rdp.fog_color[0] == 0x11u && rdp.fog_color[3] == 0xFFu);
    assert(rdp.prim_color[0] == 0xAAu && rdp.env_color[0] == 0x44u);
    assert(rdp.blend_color[3] == 0x40u);
    assert(rdp.scissor[0] == 10 && rdp.scissor[1] == 20 && rdp.scissor[2] == 310 && rdp.scissor[3] == 220);

    rgds_video_stats_t stats = {0};
    assert(rgds_video_get_stats(&stats) == RGDS_OK);
    assert(stats.tasks_executed == 1u);
    assert(stats.triangles == 4u); /* 1 + 2 (TRI2) + 1 (sub_dl) */
    assert(stats.rectangles == 1u);
    assert(stats.shader_misses == 2u);
    assert(stats.shader_hits >= 2u);
    assert(stats.texture_misses == 1u);
    assert(stats.texture_hits >= 3u);
    assert(stats.batch_flushes == 2u);
    assert(stats.swap_count == 1u);

    /* Texture range invalidation */
    rgds_video_invalidate_texture_range(0x20001000u, 256u);
    assert(rgds_video_get_stats(&stats) == RGDS_OK);
    assert(stats.texture_invalidations == 1u);
    assert(stats.active_textures == 0u);

    /* Negative controls on valid initialized subsystem */
    assert(PortRgds_RunGraphicsTask(NULL) == -1);
    OSTask bad_type = task;
    bad_type.t.type = M_AUDTASK;
    assert(PortRgds_RunGraphicsTask(&bad_type) == -1);
    OSTask null_ptr = task;
    null_ptr.t.data_ptr = NULL;
    assert(PortRgds_RunGraphicsTask(&null_ptr) == -1);
    OSTask bad_size = task;
    bad_size.t.data_size = 7u;
    assert(PortRgds_RunGraphicsTask(&bad_size) == -1);

    rgds_gbi_cmd_t bad_op_dl[] = { { (0xBBu << 24), 0u } };
    OSTask bad_op_task = task;
    bad_op_task.t.data_ptr = (uint64_t*)(void*)bad_op_dl;
    bad_op_task.t.data_size = sizeof(bad_op_dl);
    assert(PortRgds_RunGraphicsTask(&bad_op_task) == -1);

    const uint8_t unimplemented_ops[] = { RGDS_GBI_MTX, RGDS_GBI_POPMTX,
        RGDS_GBI_MOVEMEM, RGDS_GBI_MODIFYVTX, RGDS_GBI_CULLDL, RGDS_GBI_BRANCH_Z };
    for (size_t i = 0; i < sizeof(unimplemented_ops); ++i) {
        rgds_gbi_cmd_t bad[] = { {(uint32_t)unimplemented_ops[i] << 24, 0u},
            {(uint32_t)RGDS_GBI_ENDDL << 24, 0u} };
        OSTask probe_task = task;
        probe_task.t.data_ptr = (uint64_t*)(void*)bad;
        probe_task.t.data_size = sizeof(bad);
        assert(PortRgds_RunGraphicsTask(&probe_task) == -1);
    }
    rgds_gbi_cmd_t unterminated[] = {{ (uint32_t)RGDS_GBI_NOOP << 24, 0u }};
    OSTask unterminated_task = task;
    unterminated_task.t.data_ptr = (uint64_t*)(void*)unterminated;
    unterminated_task.t.data_size = sizeof(unterminated);
    assert(PortRgds_RunGraphicsTask(&unterminated_task) == -1);

    /* Single-thread owner violation test */
    thread_probe_t probe = { .task = &task, .task_rc = 0, .swap_st = RGDS_OK };
    pthread_t th;
    assert(pthread_create(&th, NULL, non_owner_thread_fn, &probe) == 0);
    assert(pthread_join(th, NULL) == 0);
    assert(probe.task_rc == -1);
    assert(probe.swap_st == RGDS_ERR_BAD_STATE);
    assert(rgds_video_get_stats(&stats) == RGDS_OK);
    assert(stats.owner_thread_violations == 2u);

    /* Suspend / resume lifecycle */
    assert(rgds_runtime_suspend(rt) == RGDS_OK);
    assert(rgds_video_is_suspended());
    assert(PortRgds_RunGraphicsTask(&task) == -1);
    assert(rgds_video_swap_buffers(NULL) == RGDS_ERR_BAD_STATE);
    assert(rgds_runtime_resume(rt) == RGDS_OK);
    assert(!rgds_video_is_suspended());
    assert(PortRgds_RunGraphicsTask(&task) == 0);
    assert(rgds_video_swap_buffers(NULL) == RGDS_OK);

    rgds_memory_free_low_arena(sub_dl);
    rgds_memory_free_low_arena(verts);
    assert(rgds_runtime_shutdown(rt) == RGDS_OK);
    assert(!rgds_video_is_initialized());
    rgds_runtime_set_active(NULL);
    rgds_runtime_destroy(rt);
}

static void test_custom_backend_separation(void) {
    mock_backend_state_t mock = {0};
    rgds_video_backend_ops_t ops = {
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = sizeof(rgds_video_backend_ops_t),
        .attach_current = mock_attach,
        .detach_destroy = mock_detach,
        .color_create = mock_color_create,
        .depth_create = mock_depth_create,
        .color_delete = mock_color_delete,
        .depth_delete = mock_depth_delete,
        .bind_target = mock_bind_target,
        .clear_target = mock_clear_target,
        .scissor = mock_scissor,
        .texture_create = mock_tex_create,
        .texture_delete = mock_tex_delete,
        .submit_batch = mock_submit_batch,
        .flush = mock_flush,
        .present_color = mock_present_color,
        .swap_buffers = mock_swap_buffers,
        .suspend = mock_suspend,
        .resume = mock_resume
    };
    rgds_video_config_t cfg = {
        .width = 320,
        .height = 240,
        .linear_present = 1,
        .backend = &ops,
        .backend_user_ctx = &mock,
        .diagnostic_only = 1
    };

    assert(rgds_video_init_with_config(NULL, &cfg) == RGDS_OK);
    assert(mock.attach_calls == 1);

    rgds_gbi_cmd_t dl[] = {
        { ((uint32_t)RGDS_GBI_SETCIMG << 24) | (2u << 19) | 319u, 0x80100000u },
        { ((uint32_t)RGDS_GBI_FILLRECT << 24) | (64u << 14) | (64u << 2), 0u },
        { ((uint32_t)RGDS_GBI_ENDDL << 24), 0u }
    };
    OSTask task;
    memset(&task, 0, sizeof(task));
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (uint64_t*)(void*)dl;
    task.t.data_size = sizeof(dl);

    assert(rgds_video_run_graphics_task(&task) == 0);
    assert(rgds_video_swap_buffers(NULL) == RGDS_OK);
    assert(mock.submit_calls == 1);
    assert(mock.total_vertices == 6u);
    assert(mock.present_calls == 1);
    assert(mock.last_present_color_id == 10u);
    assert(mock.swap_calls == 1);

    assert(rgds_video_suspend(NULL) == RGDS_OK);
    assert(mock.suspend_calls == 1);
    assert(rgds_video_resume(NULL) == RGDS_OK);
    assert(mock.resume_calls == 1);

    rgds_video_shutdown(NULL);
    assert(mock.detach_calls == 1);
}

int main(void) {
    test_negative_uninit_and_invalid_tasks();
    test_runtime_lifecycle_and_gbi_execution();
    test_custom_backend_separation();
    printf("test_p2_4_video: PASS\n");
    return 0;
}
