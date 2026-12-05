#include "rgds_perf.h"
#include "rgds_runtime.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct mock_perf_ctx_s {
    uint64_t now_ns;
    uint64_t logic_cost_ns;
    uint64_t draw_cost_ns;
    uint64_t present_cost_ns;
    int canonical_only;
    int fail_intermediate_draw;

    uint64_t logic_calls;
    uint64_t logic_timestamps[128];
    uint64_t draw_calls;
    uint64_t present_calls;
    uint64_t discard_calls;
    double alphas[128];
    uint32_t nums[128];
    uint32_t dens[128];
} mock_perf_ctx_t;

static uint64_t mock_now_ns(void* user_ctx) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    return m->now_ns;
}

static int mock_wait_until(void* user_ctx, uint64_t deadline_ns) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    if (m->now_ns < deadline_ns) {
        m->now_ns = deadline_ns;
    }
    return 1;
}

static int mock_logic_and_record(void* user_ctx) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    if (m->logic_calls < 128u) {
        m->logic_timestamps[m->logic_calls] = m->now_ns;
    }
    m->logic_calls++;
    m->now_ns += m->logic_cost_ns;
    return 1;
}

static int mock_draw_pose(void* user_ctx, uint32_t num, uint32_t den, double alpha) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    if (m->fail_intermediate_draw && num < den) {
        return 0;
    }
    if (m->draw_calls < 128u) {
        m->alphas[m->draw_calls] = alpha;
        m->nums[m->draw_calls] = num;
        m->dens[m->draw_calls] = den;
    }
    m->draw_calls++;
    m->now_ns += m->draw_cost_ns;
    return 1;
}

static int mock_present(void* user_ctx) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    m->present_calls++;
    m->now_ns += m->present_cost_ns;
    return 1;
}

static int mock_canonical_only(void* user_ctx) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    return m->canonical_only;
}

static void mock_discard(void* user_ctx) {
    mock_perf_ctx_t* m = (mock_perf_ctx_t*)user_ctx;
    m->discard_calls++;
}

static const rgds_perf_ops_t g_mock_ops = {
    .now_ns = mock_now_ns,
    .wait_until = mock_wait_until,
    .logic_and_record = mock_logic_and_record,
    .draw_pose = mock_draw_pose,
    .present = mock_present,
    .canonical_only = mock_canonical_only,
    .discard = mock_discard
};

static int approx_eq(double a, double b, double eps) {
    return fabs(a - b) <= eps;
}

static void test_20hz_to_60hz_pacing_and_alpha(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    cfg.logic_hz = 20u;
    cfg.present_hz = 60u;
    cfg.env = RGDS_PERF_ENV_QEMU;

    assert(rgds_perf_init(&perf, &cfg, UINT64_C(1000000000)) == RGDS_OK);

    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);
    m.logic_cost_ns = UINT64_C(2000000);   /* 2 ms logic */
    m.draw_cost_ns = UINT64_C(1000000);    /* 1 ms draw */
    m.present_cost_ns = UINT64_C(500000);  /* 0.5 ms swap */

    for (int i = 0; i < 4; i++) {
        assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    }

    rgds_perf_stats_t st;
    assert(rgds_perf_get_stats(&perf, &st) == RGDS_OK);
    assert(st.logic_hz == 20u);
    assert(st.present_hz == 60u);
    assert(st.target_width == 320u);
    assert(st.target_height == 240u);
    assert(st.update_ns == UINT64_C(50000000));
    assert(st.logic_updates == 4u);
    assert(st.canonical_draws == 4u);
    assert(st.interpolated_draws == 8u);
    assert(st.swap_requests == 12u);
    assert(st.dropped_intermediates == 0u);
    assert(st.overrun_updates == 0u);

    /* Verify exact 50 ms logic spacing */
    assert(m.logic_timestamps[1] - m.logic_timestamps[0] == UINT64_C(50000000));
    assert(m.logic_timestamps[2] - m.logic_timestamps[1] == UINT64_C(50000000));
    assert(m.logic_timestamps[3] - m.logic_timestamps[2] == UINT64_C(50000000));

    /* Verify interpolation alphas: 1/3, 2/3, 1.0 */
    assert(m.nums[0] == 1u && m.dens[0] == 3u && approx_eq(m.alphas[0], 1.0 / 3.0, 1e-6));
    assert(m.nums[1] == 2u && m.dens[1] == 3u && approx_eq(m.alphas[1], 2.0 / 3.0, 1e-6));
    assert(m.nums[2] == 3u && m.dens[2] == 3u && approx_eq(m.alphas[2], 1.0, 1e-6));
    assert(approx_eq(st.last_interp_alpha, 1.0, 1e-6));
}

static void test_30hz_to_60hz_sm64_pacing(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    cfg.logic_hz = 30u;
    cfg.present_hz = 60u;
    cfg.env = RGDS_PERF_ENV_DESKTOP;

    assert(rgds_perf_init(&perf, &cfg, UINT64_C(1000000000)) == RGDS_OK);

    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);
    m.logic_cost_ns = UINT64_C(2000000);
    m.draw_cost_ns = UINT64_C(1000000);
    m.present_cost_ns = UINT64_C(500000);

    for (int i = 0; i < 4; i++) {
        assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    }

    rgds_perf_stats_t st;
    assert(rgds_perf_get_stats(&perf, &st) == RGDS_OK);
    assert(st.logic_hz == 30u);
    assert(st.present_hz == 60u);
    assert(st.update_ns == RGDS_PERF_LOGIC_30HZ_NS);
    assert(st.logic_updates == 4u);
    assert(st.canonical_draws == 4u);
    assert(st.interpolated_draws == 4u);
    assert(st.swap_requests == 8u);

    /* 33.333333 ms logic spacing */
    assert(m.logic_timestamps[1] - m.logic_timestamps[0] == RGDS_PERF_LOGIC_30HZ_NS);
    assert(m.logic_timestamps[2] - m.logic_timestamps[1] == RGDS_PERF_LOGIC_30HZ_NS);

    /* Alphas: 0.5, 1.0 */
    assert(m.nums[0] == 1u && m.dens[0] == 2u && approx_eq(m.alphas[0], 0.5, 1e-6));
    assert(m.nums[1] == 2u && m.dens[1] == 2u && approx_eq(m.alphas[1], 1.0, 1e-6));
}

static void test_20hz_to_30hz_cadence(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    cfg.logic_hz = 20u;
    cfg.present_hz = 30u;

    assert(rgds_perf_init(&perf, &cfg, UINT64_C(1000000000)) == RGDS_OK);

    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);
    m.logic_cost_ns = UINT64_C(1000000);
    m.draw_cost_ns = UINT64_C(1000000);
    m.present_cost_ns = UINT64_C(500000);

    for (int i = 0; i < 4; i++) {
        assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    }

    rgds_perf_stats_t st;
    assert(rgds_perf_get_stats(&perf, &st) == RGDS_OK);
    assert(st.logic_updates == 4u);
    assert(st.canonical_draws == 4u);
    assert(st.hidden_canonical == 2u);
    assert(m.discard_calls == 2u);
    assert(st.swap_requests == 6u); /* 4 logic * 1.5 = 6 presents (30 Hz) */
}

static void test_overrun_drops_intermediates_and_preserves_cadence(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    cfg.logic_hz = 20u;
    cfg.present_hz = 60u;
    assert(rgds_perf_init(&perf, &cfg, UINT64_C(1000000000)) == RGDS_OK);

    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);

    /* Step 0: normal 2ms logic */
    m.logic_cost_ns = UINT64_C(2000000);
    m.draw_cost_ns = UINT64_C(1000000);
    m.present_cost_ns = UINT64_C(500000);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);

    /* Step 1: 28ms logic -> pose 1 (deadline 16.67ms) dropped gracefully, pose 2 & 3 run */
    m.logic_cost_ns = UINT64_C(28000000);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    assert(perf.dropped_intermediates == 1u);
    assert(perf.late_intermediates == 1u);

    /* Step 2: severe 75ms logic overrun -> both intermediates dropped, overrun_updates == 1 */
    m.logic_cost_ns = UINT64_C(75000000);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    assert(perf.overrun_updates == 1u);
    assert(perf.overrun_ns > 0u);
    uint64_t after_overrun_ns = m.now_ns;

    /* Step 3: normal 2ms logic -> must NOT accelerate to catch up; waits full 50 ms from overrun */
    m.logic_cost_ns = UINT64_C(2000000);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    assert(m.logic_timestamps[3] >= after_overrun_ns);
    assert(m.logic_timestamps[3] - m.logic_timestamps[2] >= UINT64_C(50000000));
}

static void test_swap_lead_cap_4ms(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    assert(rgds_perf_init(&perf, &cfg, UINT64_C(1000000000)) == RGDS_OK);

    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);
    m.logic_cost_ns = UINT64_C(1000000);
    m.draw_cost_ns = UINT64_C(1000000);
    m.present_cost_ns = UINT64_C(10000000); /* 10 ms swap blocking > 4 ms cap */

    for (int i = 0; i < 10; i++) {
        assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
        assert(perf.swap_lead_valid == 1);
        assert(perf.swap_lead_ns <= RGDS_PERF_MAX_SWAP_LEAD_NS);
    }
    assert(perf.swap_lead_ns == RGDS_PERF_MAX_SWAP_LEAD_NS);

    /* Now reduce swap cost to 1 ms and verify EMA decays smoothly */
    m.present_cost_ns = UINT64_C(1000000);
    for (int i = 0; i < 20; i++) {
        assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    }
    assert(perf.swap_lead_ns >= UINT64_C(999000) && perf.swap_lead_ns <= UINT64_C(1050000));
}

static void test_percentiles_and_long_session(void) {
    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);

    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    cfg.clock_ns = mock_now_ns;
    cfg.clock_ctx = &m;
    assert(rgds_perf_init(&perf, &cfg, m.now_ns) == RGDS_OK);

    /* Cannot compute percentiles with 0 samples */
    double p95 = 0.0, p99 = 0.0;
    assert(rgds_perf_draw_percentiles(&perf, &p95, &p99) == RGDS_ERR_BAD_STATE);

    /* Feed 101 frames -> 100 intervals: 95 @ 16ms, 4 @ 20ms, 1 @ 30ms */
    assert(rgds_perf_begin_frame(&perf) == RGDS_OK);
    m.now_ns += UINT64_C(1000000);
    assert(rgds_perf_end_frame(&perf) == RGDS_OK);

    for (int i = 0; i < 100; i++) {
        uint64_t interval = UINT64_C(16000000);
        if (i >= 95 && i < 99) {
            interval = UINT64_C(20000000);
        } else if (i == 99) {
            interval = UINT64_C(30000000);
        }
        m.now_ns += interval - UINT64_C(1000000);
        assert(rgds_perf_begin_frame(&perf) == RGDS_OK);
        m.now_ns += UINT64_C(1000000);
        assert(rgds_perf_end_frame(&perf) == RGDS_OK);
    }

    assert(rgds_perf_draw_percentiles(&perf, &p95, &p99) == RGDS_OK);
    assert(approx_eq(p95, 16.0, 1e-6));
    assert(approx_eq(p99, 20.0, 1e-6));
    assert(rgds_perf_swap_percentiles(&perf, &p95, &p99) == RGDS_OK);
    assert(approx_eq(p95, 16.0, 1e-6));
    assert(approx_eq(p99, 20.0, 1e-6));

    /* Long-session ring wraparound (> 4096 samples) */
    for (size_t i = 0; i < 4500u; i++) {
        m.now_ns += UINT64_C(16666666);
        assert(rgds_perf_begin_frame(&perf) == RGDS_OK);
        m.now_ns += UINT64_C(1000);
        assert(rgds_perf_end_frame(&perf) == RGDS_OK);
    }
    rgds_perf_stats_t st;
    assert(rgds_perf_get_stats(&perf, &st) == RGDS_OK);
    assert(st.draw_interval_count == RGDS_PERF_HISTORY_CAP);
    assert(st.swap_interval_count == RGDS_PERF_HISTORY_CAP);
}

static void test_suspend_resume_and_telemetry(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();
    assert(rgds_perf_init(&perf, &cfg, UINT64_C(1000000000)) == RGDS_OK);

    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(1000000000);
    m.logic_cost_ns = UINT64_C(2000000);
    m.draw_cost_ns = UINT64_C(1000000);
    m.present_cost_ns = UINT64_C(500000);

    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);

    /* Suspend */
    assert(rgds_perf_suspend_at(&perf, m.now_ns) == RGDS_OK);
    assert(rgds_perf_suspend_at(&perf, m.now_ns) == RGDS_ERR_BAD_STATE);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 0);
    assert(rgds_perf_begin_frame(&perf) == RGDS_ERR_BAD_STATE);

    /* Advance clock 10 minutes during suspend */
    m.now_ns += UINT64_C(600000000000);
    assert(rgds_perf_resume_at(&perf, m.now_ns) == RGDS_OK);
    assert(rgds_perf_resume_at(&perf, m.now_ns) == RGDS_ERR_BAD_STATE);

    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);
    assert(rgds_perf_step(&perf, &g_mock_ops, &m) == 1);

    rgds_perf_stats_t st;
    assert(rgds_perf_get_stats(&perf, &st) == RGDS_OK);
    assert(st.late_updates == 0u);
    assert(st.suspend_count == 1u);
    assert(st.resume_count == 1u);

    double p95 = 0.0, p99 = 0.0;
    assert(rgds_perf_draw_percentiles(&perf, &p95, &p99) == RGDS_OK);
    assert(p99 < 100.0); /* Must NOT include the 600s suspend gap */

    /* Telemetry counters */
    rgds_perf_record_batch(&perf, 12u);
    rgds_perf_record_state_change(&perf, 5u);
    rgds_perf_record_readback(&perf, 1u);
    rgds_perf_record_buffer_reuse(&perf, 8u);
    rgds_perf_record_allocation(&perf, 2u);
    assert(rgds_perf_get_stats(&perf, &st) == RGDS_OK);
    assert(st.telemetry.batches_submitted == 12u);
    assert(st.telemetry.state_changes == 5u);
    assert(st.telemetry.readbacks == 1u);
    assert(st.telemetry.buffer_reuses == 8u);
    assert(st.telemetry.allocations == 2u);
}

static void test_env_tagging_and_validation(void) {
    rgds_perf_t perf;
    rgds_perf_config_t cfg = rgds_perf_default_config();

    /* Invalid cadences rejected */
    cfg.logic_hz = 30u;
    cfg.present_hz = 20u;
    assert(rgds_perf_init(&perf, &cfg, 0u) == RGDS_ERR_INVALID_ARG);

    cfg.logic_hz = 20u;
    cfg.present_hz = 45u;
    assert(rgds_perf_init(&perf, &cfg, 0u) == RGDS_ERR_INVALID_ARG);

    /* Valid init + environment tags */
    cfg = rgds_perf_default_config();
    cfg.env = RGDS_PERF_ENV_QEMU;
    assert(rgds_perf_init(&perf, &cfg, 0u) == RGDS_OK);
    assert(rgds_perf_get_env(&perf) == RGDS_PERF_ENV_QEMU);
    assert(strcmp(rgds_perf_env_str(RGDS_PERF_ENV_QEMU), "qemu") == 0);
    assert(rgds_perf_is_physical_device(RGDS_PERF_ENV_QEMU) == 0);

    assert(rgds_perf_set_env(&perf, RGDS_PERF_ENV_DESKTOP) == RGDS_OK);
    assert(strcmp(rgds_perf_env_str(RGDS_PERF_ENV_DESKTOP), "desktop") == 0);
    assert(rgds_perf_is_physical_device(RGDS_PERF_ENV_DESKTOP) == 0);

    assert(rgds_perf_set_env(&perf, RGDS_PERF_ENV_RGDS_PLUS) == RGDS_OK);
    assert(strcmp(rgds_perf_env_str(RGDS_PERF_ENV_RGDS_PLUS), "rgds-plus") == 0);
    assert(rgds_perf_is_physical_device(RGDS_PERF_ENV_RGDS_PLUS) == 1);

    assert(rgds_perf_set_env(&perf, (rgds_perf_env_t)99) == RGDS_ERR_INVALID_ARG);
}

static void dummy_main_entry(void* arg) {
    (void)arg;
}

static void test_runtime_subsys_perf_integration(void) {
    mock_perf_ctx_t m;
    memset(&m, 0, sizeof(m));
    m.now_ns = UINT64_C(5000000000);

    rgds_runtime_ctx_t* rt = rgds_runtime_create();
    assert(rt != NULL);

    rgds_perf_config_t cfg = rgds_perf_default_config();
    cfg.logic_hz = 30u;
    cfg.present_hz = 60u;
    cfg.env = RGDS_PERF_ENV_QEMU;
    cfg.clock_ns = mock_now_ns;
    cfg.clock_ctx = &m;

    assert(rgds_perf_subsystem_register(rt, &cfg) == RGDS_OK);

    rgds_game_descriptor_t game;
    memset(&game, 0, sizeof(game));
    game.magic = RGDS_GAME_DESCRIPTOR_MAGIC;
    game.struct_size = sizeof(game);
    game.abi_version = RGDS_RUNTIME_ABI_VERSION;
    game.title_id = "sm64-test";
    game.title_name = "SM64 Test";
    game.main_entry = dummy_main_entry;

    assert(rgds_runtime_init(rt, &game) == RGDS_OK);
    assert(rgds_perf_is_initialized() == 1);
    assert(rgds_perf_global() != NULL);

    const rgds_perf_vtable_t* vt =
        (const rgds_perf_vtable_t*)rgds_runtime_get_vtable(rt, RGDS_SUBSYS_PERF);
    assert(vt != NULL);
    assert(vt->abi_version == RGDS_RUNTIME_ABI_VERSION);
    assert(vt->begin_frame != NULL && vt->end_frame != NULL);

    assert(vt->begin_frame(NULL) == RGDS_OK);
    m.now_ns += UINT64_C(2000000);
    assert(vt->end_frame(NULL) == RGDS_OK);

    assert(rgds_runtime_suspend(rt) == RGDS_OK);
    assert(rgds_perf_is_suspended() == 1);
    assert(vt->begin_frame(NULL) == RGDS_ERR_BAD_STATE);

    m.now_ns += UINT64_C(1000000000);
    assert(rgds_runtime_resume(rt) == RGDS_OK);
    assert(rgds_perf_is_suspended() == 0);
    assert(vt->begin_frame(NULL) == RGDS_OK);
    m.now_ns += UINT64_C(2000000);
    assert(vt->end_frame(NULL) == RGDS_OK);

    assert(rgds_runtime_shutdown(rt) == RGDS_OK);
    assert(rgds_perf_is_initialized() == 0);
    rgds_runtime_destroy(rt);
}

int main(void) {
    test_20hz_to_60hz_pacing_and_alpha();
    test_30hz_to_60hz_sm64_pacing();
    test_20hz_to_30hz_cadence();
    test_overrun_drops_intermediates_and_preserves_cadence();
    test_swap_lead_cap_4ms();
    test_percentiles_and_long_session();
    test_suspend_resume_and_telemetry();
    test_env_tagging_and_validation();
    test_runtime_subsys_perf_integration();
    printf("test_p2_9_perf: ALL PASSED\n");
    return 0;
}
