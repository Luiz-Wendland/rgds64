#ifndef RGDS_EVENTS_H
#define RGDS_EVENTS_H

#include "rgds_runtime.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_N64_TICKS_PER_SEC UINT64_C(46875000)
#define RGDS_EVENTS_MAX_TIMERS 64u
#define RGDS_TIMER_INVALID_ID UINT32_C(0)

typedef uint32_t rgds_timer_id_t;

/* Return 0 on successful delivery, non-zero (e.g. -1) if queue is full / delivery failed. */
typedef int32_t (*rgds_event_deliver_fn)(void* queue, uintptr_t msg, void* user_ctx);

/* Deterministic test clock callback returning raw monotonic nanoseconds. */
typedef uint64_t (*rgds_events_clock_fn)(void* user_ctx);

typedef struct rgds_events_stats_s {
    uint64_t pumped_calls;
    uint64_t expirations_total;
    uint64_t deliveries_succeeded;
    uint64_t deliveries_dropped;
    uint64_t coalesced_skips;
    uint32_t active_timers;
} rgds_events_stats_t;

/* Lifecycle */
rgds_status_t rgds_events_init(rgds_runtime_ctx_t* ctx);
void rgds_events_shutdown(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_events_suspend(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_events_resume(rgds_runtime_ctx_t* ctx);

/* Clock & N64 46.875 MHz tick domain */
uint64_t rgds_events_monotonic_ns(void);
uint64_t rgds_events_ns_to_ticks(uint64_t ns);
uint64_t rgds_events_ticks_to_ns(uint64_t ticks);
uint64_t rgds_events_raw_ticks(void);
uint64_t rgds_events_get_time(void);
void rgds_events_set_time(uint64_t ticks);

/* Deterministic clock injection for unit tests (pass NULL to restore CLOCK_MONOTONIC) */
void rgds_events_set_test_clock(rgds_events_clock_fn clock_fn, void* user_ctx);

/* Delivery callback binding (e.g. rgds_sched_mesg_send) */
void rgds_events_set_delivery_callback(rgds_event_deliver_fn deliver_fn, void* user_ctx);

/* Bounded cooperative timer service */
rgds_status_t rgds_timer_start(
    uint64_t countdown_ticks,
    uint64_t interval_ticks,
    void* queue,
    uintptr_t msg,
    rgds_timer_id_t* out_id);

rgds_status_t rgds_timer_stop(rgds_timer_id_t id);

rgds_status_t rgds_timer_rearm(
    rgds_timer_id_t id,
    uint64_t countdown_ticks,
    uint64_t interval_ticks);

/* Cooperative pump & scheduler wait integration */
uint32_t rgds_events_pump(void);
uint64_t rgds_events_next_deadline_ns(void);
void rgds_events_get_stats(rgds_events_stats_t* out_stats);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_EVENTS_H */
