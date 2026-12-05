#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "rgds_events.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct test_clock_s {
    uint64_t now_ns;
} test_clock_t;

static uint64_t test_clock_read(void* user_ctx) {
    const test_clock_t* clk = (const test_clock_t*)user_ctx;
    return clk->now_ns;
}

typedef struct test_queue_s {
    uintptr_t items[16];
    uint32_t count;
    uint32_t capacity;
} test_queue_t;

static int32_t test_deliver(void* queue, uintptr_t msg, void* user_ctx) {
    (void)user_ctx;
    test_queue_t* q = (test_queue_t*)queue;
    if (q == NULL || q->count >= q->capacity || q->count >= 16u) {
        return -1;
    }
    q->items[q->count++] = msg;
    return 0;
}

static void test_lifecycle_and_state_guards(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);

    assert(rgds_events_suspend(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_events_resume(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_events_pump() == 0u);
    assert(rgds_events_next_deadline_ns() == UINT64_MAX);

    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(100u, 0u, NULL, 1u, &tid) == RGDS_ERR_BAD_STATE);

    assert(rgds_events_init(ctx) == RGDS_OK);
    assert(rgds_events_init(ctx) == RGDS_ERR_ALREADY_INIT);

    assert(rgds_events_resume(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_events_suspend(ctx) == RGDS_OK);
    assert(rgds_events_suspend(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_events_resume(ctx) == RGDS_OK);
    assert(rgds_events_resume(ctx) == RGDS_ERR_BAD_STATE);

    rgds_events_shutdown(ctx);
    rgds_events_shutdown(ctx); /* idempotent */
    rgds_runtime_destroy(ctx);
}

static void test_tick_conversion(void) {
    assert(rgds_events_ns_to_ticks(UINT64_C(0)) == UINT64_C(0));
    assert(rgds_events_ticks_to_ns(UINT64_C(0)) == UINT64_C(0));
    assert(rgds_events_ns_to_ticks(UINT64_C(1000000000)) == RGDS_N64_TICKS_PER_SEC);
    assert(rgds_events_ticks_to_ns(RGDS_N64_TICKS_PER_SEC) == UINT64_C(1000000000));
    assert(rgds_events_ns_to_ticks(UINT64_C(64)) == UINT64_C(3));
    assert(rgds_events_ticks_to_ns(UINT64_C(3)) == UINT64_C(64));

    /* 10 hours in ns -> no 64-bit intermediate overflow */
    uint64_t ten_hours_ns = UINT64_C(36000) * UINT64_C(1000000000);
    uint64_t ten_hours_ticks = UINT64_C(36000) * RGDS_N64_TICKS_PER_SEC;
    assert(rgds_events_ns_to_ticks(ten_hours_ns) == ten_hours_ticks);
    assert(rgds_events_ticks_to_ns(ten_hours_ticks) == ten_hours_ns);
}

static void test_real_clock_monotonic(void) {
    assert(rgds_events_init(NULL) == RGDS_OK);

    test_queue_t q = {.count = 0u, .capacity = 4u};
    rgds_events_set_delivery_callback(test_deliver, NULL);

    uint64_t t1 = rgds_events_monotonic_ns();
    uint64_t ticks1 = rgds_events_raw_ticks();

    /* Arm a 1ms one-shot timer on real CLOCK_MONOTONIC */
    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(UINT64_C(46875), 0u, &q, (uintptr_t)0xCAFEu, &tid) == RGDS_OK);
    assert(tid != RGDS_TIMER_INVALID_ID);

    struct timespec req = {.tv_sec = 0, .tv_nsec = 4000000L}; /* 4 ms */
    nanosleep(&req, NULL);

    uint64_t t2 = rgds_events_monotonic_ns();
    uint64_t ticks2 = rgds_events_raw_ticks();
    assert(t2 > t1);
    assert(ticks2 > ticks1);

    uint32_t delivered = rgds_events_pump();
    assert(delivered == 1u);
    assert(q.count == 1u);
    assert(q.items[0] == (uintptr_t)0xCAFEu);

    rgds_events_shutdown(NULL);
}

static void test_os_set_time_isolation(void) {
    test_clock_t clk = {.now_ns = UINT64_C(100000000)}; /* 100 ms */
    test_queue_t q = {.count = 0u, .capacity = 4u};

    assert(rgds_events_init(NULL) == RGDS_OK);
    rgds_events_set_test_clock(test_clock_read, &clk);
    rgds_events_set_delivery_callback(test_deliver, NULL);

    /* Arm 1ms timer -> deadline 101ms */
    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(UINT64_C(46875), 0u, &q, (uintptr_t)0x1111u, &tid) == RGDS_OK);
    uint64_t deadline_before = rgds_events_next_deadline_ns();
    assert(deadline_before == UINT64_C(101000000));

    /* Set logical time to 0 and then near UINT64_MAX wrap */
    rgds_events_set_time(UINT64_C(0));
    assert(rgds_events_get_time() == UINT64_C(0));
    assert(rgds_events_next_deadline_ns() == deadline_before);

    rgds_events_set_time(UINT64_C(0xFFFFFFFFFFFFFF00));
    assert(rgds_events_get_time() == UINT64_C(0xFFFFFFFFFFFFFF00));
    assert(rgds_events_next_deadline_ns() == deadline_before);

    /* Advance 1ms: logical time wraps cleanly, timer still fires at 101ms */
    clk.now_ns += UINT64_C(1000000);
    assert(rgds_events_get_time() == UINT64_C(0xFFFFFFFFFFFFFF00) + UINT64_C(46875));
    assert(rgds_events_pump() == 1u);
    assert(q.count == 1u);
    assert(q.items[0] == (uintptr_t)0x1111u);

    rgds_events_shutdown(NULL);
}

static void test_start_cancel_rearm_and_capacity(void) {
    test_clock_t clk = {.now_ns = UINT64_C(0)};
    test_queue_t q = {.count = 0u, .capacity = 16u};

    assert(rgds_events_init(NULL) == RGDS_OK);
    rgds_events_set_test_clock(test_clock_read, &clk);
    rgds_events_set_delivery_callback(test_deliver, NULL);

    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(0u, 0u, &q, 1u, &tid) == RGDS_ERR_INVALID_ARG);
    assert(rgds_timer_start(100u, 0u, &q, 1u, NULL) == RGDS_ERR_INVALID_ARG);
    assert(rgds_timer_stop(RGDS_TIMER_INVALID_ID) == RGDS_ERR_INVALID_ARG);
    assert(rgds_timer_rearm(RGDS_TIMER_INVALID_ID, 100u, 0u) == RGDS_ERR_INVALID_ARG);

    /* Zero countdown uses interval (46875 ticks = 1ms) */
    assert(rgds_timer_start(0u, UINT64_C(46875), &q, (uintptr_t)0xA1u, &tid) == RGDS_OK);
    assert(rgds_events_next_deadline_ns() == UINT64_C(1000000));

    /* Rearm to +5ms */
    assert(rgds_timer_rearm(tid, UINT64_C(234375), 0u) == RGDS_OK);
    assert(rgds_events_next_deadline_ns() == UINT64_C(5000000));

    clk.now_ns = UINT64_C(2000000);
    assert(rgds_events_pump() == 0u);

    /* Cancel before firing */
    assert(rgds_timer_stop(tid) == RGDS_OK);
    assert(rgds_timer_stop(tid) == RGDS_ERR_BAD_STATE);
    assert(rgds_timer_rearm(tid, 100u, 0u) == RGDS_ERR_BAD_STATE);
    assert(rgds_events_next_deadline_ns() == UINT64_MAX);

    clk.now_ns = UINT64_C(10000000);
    assert(rgds_events_pump() == 0u);
    assert(q.count == 0u);

    /* Bounded 64-slot capacity */
    rgds_timer_id_t ids[RGDS_EVENTS_MAX_TIMERS];
    for (uint32_t i = 0u; i < RGDS_EVENTS_MAX_TIMERS; ++i) {
        assert(rgds_timer_start(UINT64_C(46875), 0u, &q, (uintptr_t)(i + 1u), &ids[i]) == RGDS_OK);
    }
    rgds_timer_id_t extra = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(UINT64_C(46875), 0u, &q, 999u, &extra) == RGDS_ERR_RESOURCE_LIMIT);
    assert(extra == RGDS_TIMER_INVALID_ID);

    assert(rgds_timer_stop(ids[0]) == RGDS_OK);
    assert(rgds_timer_start(UINT64_C(46875), 0u, &q, 999u, &extra) == RGDS_OK);

    rgds_events_shutdown(NULL);
}

static void test_periodic_coalescing_no_phase_drift(void) {
    test_clock_t clk = {.now_ns = UINT64_C(0)};
    test_queue_t q = {.count = 0u, .capacity = 16u};

    assert(rgds_events_init(NULL) == RGDS_OK);
    rgds_events_set_test_clock(test_clock_read, &clk);
    rgds_events_set_delivery_callback(test_deliver, NULL);

    /* 1ms periodic timer */
    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(UINT64_C(46875), UINT64_C(46875), &q, (uintptr_t)0x55u, &tid) == RGDS_OK);

    /* Jump 5.3 ms into the future -> coalesces 5 expirations into 1 delivery, 4 skipped */
    clk.now_ns = UINT64_C(5300000);
    assert(rgds_events_pump() == 1u);
    assert(q.count == 1u);

    rgds_events_stats_t stats;
    rgds_events_get_stats(&stats);
    assert(stats.expirations_total == UINT64_C(1));
    assert(stats.deliveries_succeeded == UINT64_C(1));
    assert(stats.coalesced_skips == UINT64_C(4));

    /* Next deadline must be aligned to 6.0ms (zero phase drift) */
    assert(rgds_events_next_deadline_ns() == UINT64_C(6000000));

    clk.now_ns = UINT64_C(5999999);
    assert(rgds_events_pump() == 0u);

    clk.now_ns = UINT64_C(6000000);
    assert(rgds_events_pump() == 1u);
    assert(rgds_events_next_deadline_ns() == UINT64_C(7000000));

    rgds_events_shutdown(NULL);
}

static void test_queue_full_overload_accounting(void) {
    test_clock_t clk = {.now_ns = UINT64_C(0)};
    test_queue_t q = {.count = 0u, .capacity = 2u};

    assert(rgds_events_init(NULL) == RGDS_OK);
    rgds_events_set_test_clock(test_clock_read, &clk);
    rgds_events_set_delivery_callback(test_deliver, NULL);

    for (uint32_t i = 0u; i < 4u; ++i) {
        rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
        assert(rgds_timer_start(UINT64_C(46875), 0u, &q, (uintptr_t)(0x200u + i), &tid) == RGDS_OK);
    }

    clk.now_ns = UINT64_C(1000000);
    uint32_t delivered = rgds_events_pump();
    assert(delivered == 2u);
    assert(q.count == 2u);

    rgds_events_stats_t stats;
    rgds_events_get_stats(&stats);
    assert(stats.expirations_total == UINT64_C(4));
    assert(stats.deliveries_succeeded == UINT64_C(2));
    assert(stats.deliveries_dropped == UINT64_C(2));
    assert(stats.active_timers == 0u);

    /* NULL callback also counts as dropped, never silent fake success */
    rgds_events_set_delivery_callback(NULL, NULL);
    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(UINT64_C(46875), 0u, &q, (uintptr_t)0x300u, &tid) == RGDS_OK);
    clk.now_ns = UINT64_C(2000000);
    assert(rgds_events_pump() == 0u);

    rgds_events_get_stats(&stats);
    assert(stats.deliveries_dropped == UINT64_C(3));

    rgds_events_shutdown(NULL);
}

static void test_suspend_resume_no_storm(void) {
    test_clock_t clk = {.now_ns = UINT64_C(10000000)}; /* 10ms */
    test_queue_t q = {.count = 0u, .capacity = 8u};

    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    assert(rgds_events_init(ctx) == RGDS_OK);
    rgds_events_set_test_clock(test_clock_read, &clk);
    rgds_events_set_delivery_callback(test_deliver, NULL);

    /* Arm 10ms periodic timer at t=10ms -> deadline 20ms */
    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    assert(rgds_timer_start(UINT64_C(468750), UINT64_C(468750), &q, (uintptr_t)0x77u, &tid) == RGDS_OK);

    /* Advance 2ms -> t=12ms */
    clk.now_ns += UINT64_C(2000000);
    assert(rgds_events_monotonic_ns() == UINT64_C(12000000));
    assert(rgds_events_suspend(ctx) == RGDS_OK);

    /* Host sleeps 100 seconds while suspended */
    clk.now_ns += UINT64_C(100000000000);
    assert(rgds_events_monotonic_ns() == UINT64_C(12000000));
    assert(rgds_events_next_deadline_ns() == UINT64_MAX);
    assert(rgds_events_pump() == 0u);

    assert(rgds_events_resume(ctx) == RGDS_OK);
    assert(rgds_events_monotonic_ns() == UINT64_C(12000000));
    assert(rgds_events_next_deadline_ns() == UINT64_C(20000000));
    assert(rgds_events_pump() == 0u);

    /* Advance 8ms -> hits 20ms active time and fires once */
    clk.now_ns += UINT64_C(8000000);
    assert(rgds_events_monotonic_ns() == UINT64_C(20000000));
    assert(rgds_events_pump() == 1u);
    assert(q.count == 1u);
    assert(rgds_events_next_deadline_ns() == UINT64_C(30000000));

    rgds_events_stats_t stats;
    rgds_events_get_stats(&stats);
    assert(stats.coalesced_skips == UINT64_C(0));

    rgds_events_shutdown(ctx);
    rgds_runtime_destroy(ctx);
}

int main(void) {
    test_lifecycle_and_state_guards();
    test_tick_conversion();
    test_real_clock_monotonic();
    test_os_set_time_isolation();
    test_start_cancel_rearm_and_capacity();
    test_periodic_coalescing_no_phase_drift();
    test_queue_full_overload_accounting();
    test_suspend_resume_no_storm();

    printf("test_p2_2_events: ALL PASSED\n");
    return 0;
}
