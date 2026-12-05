#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "rgds_events.h"

#include <string.h>
#include <time.h>

typedef struct rgds_timer_slot_s {
    uint8_t active;
    uint16_t generation;
    uint64_t anchor_ns;
    uint64_t next_offset_ticks;
    uint64_t interval_ticks;
    uint64_t deadline_ns;
    void* queue;
    uintptr_t msg;
} rgds_timer_slot_t;

typedef struct rgds_events_state_s {
    int initialized;
    int suspended;

    uint64_t base_ns;
    uint64_t suspend_start_ns;
    uint64_t suspended_total_ns;
    uint64_t logical_time_offset_ticks;

    rgds_events_clock_fn test_clock_fn;
    void* test_clock_ctx;

    rgds_event_deliver_fn deliver_fn;
    void* deliver_user_ctx;

    rgds_timer_slot_t timers[RGDS_EVENTS_MAX_TIMERS];
    uint32_t active_count;
    rgds_events_stats_t stats;
} rgds_events_state_t;

static rgds_events_state_t g_events;

static uint64_t rgds_add_sat_u64(uint64_t a, uint64_t b) {
    if (UINT64_MAX - a < b) {
        return UINT64_MAX;
    }
    return a + b;
}

static uint64_t rgds_read_host_monotonic_ns(void) {
    if (g_events.test_clock_fn != NULL) {
        return g_events.test_clock_fn(g_events.test_clock_ctx);
    }
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static uint64_t rgds_events_active_ns_locked(void) {
    uint64_t raw = g_events.suspended ? g_events.suspend_start_ns : rgds_read_host_monotonic_ns();
    uint64_t offset = g_events.base_ns + g_events.suspended_total_ns;
    if (raw <= offset) {
        return 0u;
    }
    return raw - offset;
}

static uint16_t rgds_next_generation(uint16_t gen) {
    uint16_t next = (uint16_t)(gen + 1u);
    return (next == 0u) ? 1u : next;
}

static rgds_timer_id_t rgds_encode_timer_id(uint32_t idx, uint16_t gen) {
    return ((uint32_t)gen << 16) | (idx & 0xFFFFu);
}

static int rgds_decode_timer_id(rgds_timer_id_t id, uint32_t* out_idx) {
    if (id == RGDS_TIMER_INVALID_ID || out_idx == NULL) {
        return 0;
    }
    uint32_t idx = id & 0xFFFFu;
    uint16_t gen = (uint16_t)(id >> 16);
    if (idx >= RGDS_EVENTS_MAX_TIMERS || gen == 0u) {
        return 0;
    }
    if (!g_events.timers[idx].active || g_events.timers[idx].generation != gen) {
        return 0;
    }
    *out_idx = idx;
    return 1;
}

static void rgds_arm_slot(
    rgds_timer_slot_t* slot,
    uint64_t now_ns,
    uint64_t countdown_ticks,
    uint64_t interval_ticks) {
    uint64_t effective_countdown = (countdown_ticks != 0u) ? countdown_ticks : interval_ticks;
    slot->anchor_ns = now_ns;
    slot->next_offset_ticks = effective_countdown;
    slot->interval_ticks = interval_ticks;
    slot->deadline_ns = rgds_add_sat_u64(now_ns, rgds_events_ticks_to_ns(effective_countdown));
}

rgds_status_t rgds_events_init(rgds_runtime_ctx_t* ctx) {
    if (g_events.initialized) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_ALREADY_INIT, "rgds_events already initialized");
        }
        return RGDS_ERR_ALREADY_INIT;
    }

    memset(&g_events, 0, sizeof(g_events));
    for (uint32_t i = 0u; i < RGDS_EVENTS_MAX_TIMERS; ++i) {
        g_events.timers[i].generation = 1u;
    }

    g_events.base_ns = rgds_read_host_monotonic_ns();
    g_events.initialized = 1;
    g_events.suspended = 0;
    return RGDS_OK;
}

void rgds_events_shutdown(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    memset(&g_events, 0, sizeof(g_events));
}

rgds_status_t rgds_events_suspend(rgds_runtime_ctx_t* ctx) {
    if (!g_events.initialized || g_events.suspended) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "rgds_events cannot suspend in current state");
        }
        return RGDS_ERR_BAD_STATE;
    }

    g_events.suspend_start_ns = rgds_read_host_monotonic_ns();
    g_events.suspended = 1;
    return RGDS_OK;
}

rgds_status_t rgds_events_resume(rgds_runtime_ctx_t* ctx) {
    if (!g_events.initialized || !g_events.suspended) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_BAD_STATE, "rgds_events cannot resume in current state");
        }
        return RGDS_ERR_BAD_STATE;
    }

    uint64_t now_raw = rgds_read_host_monotonic_ns();
    if (now_raw > g_events.suspend_start_ns) {
        g_events.suspended_total_ns += (now_raw - g_events.suspend_start_ns);
    }
    g_events.suspend_start_ns = 0u;
    g_events.suspended = 0;
    return RGDS_OK;
}

uint64_t rgds_events_monotonic_ns(void) {
    if (!g_events.initialized) {
        return rgds_read_host_monotonic_ns();
    }
    return rgds_events_active_ns_locked();
}

uint64_t rgds_events_ns_to_ticks(uint64_t ns) {
#ifdef __SIZEOF_INT128__
    return (uint64_t)(((__uint128_t)ns * RGDS_N64_TICKS_PER_SEC) / UINT64_C(1000000000));
#else
    /* 46875000 / 1000000000 == 3 / 64 exactly */
    return (ns / UINT64_C(64)) * UINT64_C(3) + ((ns % UINT64_C(64)) * UINT64_C(3)) / UINT64_C(64);
#endif
}

uint64_t rgds_events_ticks_to_ns(uint64_t ticks) {
#ifdef __SIZEOF_INT128__
    return (uint64_t)(((__uint128_t)ticks * UINT64_C(1000000000)) / RGDS_N64_TICKS_PER_SEC);
#else
    /* 1000000000 / 46875000 == 64 / 3 exactly */
    return (ticks / UINT64_C(3)) * UINT64_C(64) + ((ticks % UINT64_C(3)) * UINT64_C(64)) / UINT64_C(3);
#endif
}

uint64_t rgds_events_raw_ticks(void) {
    return rgds_events_ns_to_ticks(rgds_events_monotonic_ns());
}

uint64_t rgds_events_get_time(void) {
    return rgds_events_raw_ticks() + g_events.logical_time_offset_ticks;
}

void rgds_events_set_time(uint64_t ticks) {
    g_events.logical_time_offset_ticks = ticks - rgds_events_raw_ticks();
}

void rgds_events_set_test_clock(rgds_events_clock_fn clock_fn, void* user_ctx) {
    g_events.test_clock_fn = clock_fn;
    g_events.test_clock_ctx = user_ctx;
    g_events.suspended = 0;
    g_events.suspend_start_ns = 0u;
    g_events.suspended_total_ns = 0u;
    g_events.base_ns = (clock_fn != NULL) ? 0u : rgds_read_host_monotonic_ns();
}

void rgds_events_set_delivery_callback(rgds_event_deliver_fn deliver_fn, void* user_ctx) {
    g_events.deliver_fn = deliver_fn;
    g_events.deliver_user_ctx = user_ctx;
}

rgds_status_t rgds_timer_start(
    uint64_t countdown_ticks,
    uint64_t interval_ticks,
    void* queue,
    uintptr_t msg,
    rgds_timer_id_t* out_id) {
    if (!g_events.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (out_id == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_id = RGDS_TIMER_INVALID_ID;

    if (countdown_ticks == 0u && interval_ticks == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }

    uint32_t free_idx = RGDS_EVENTS_MAX_TIMERS;
    for (uint32_t i = 0u; i < RGDS_EVENTS_MAX_TIMERS; ++i) {
        if (!g_events.timers[i].active) {
            free_idx = i;
            break;
        }
    }
    if (free_idx >= RGDS_EVENTS_MAX_TIMERS) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    rgds_timer_slot_t* slot = &g_events.timers[free_idx];
    uint16_t gen = rgds_next_generation(slot->generation);
    slot->generation = gen;
    slot->active = 1u;
    slot->queue = queue;
    slot->msg = msg;

    uint64_t now_ns = rgds_events_active_ns_locked();
    rgds_arm_slot(slot, now_ns, countdown_ticks, interval_ticks);

    g_events.active_count++;
    *out_id = rgds_encode_timer_id(free_idx, gen);
    return RGDS_OK;
}

rgds_status_t rgds_timer_stop(rgds_timer_id_t id) {
    if (!g_events.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (id == RGDS_TIMER_INVALID_ID) {
        return RGDS_ERR_INVALID_ARG;
    }

    uint32_t idx = 0u;
    if (!rgds_decode_timer_id(id, &idx)) {
        return RGDS_ERR_BAD_STATE;
    }

    rgds_timer_slot_t* slot = &g_events.timers[idx];
    slot->active = 0u;
    slot->generation = rgds_next_generation(slot->generation);
    slot->queue = NULL;
    slot->msg = 0u;
    if (g_events.active_count > 0u) {
        g_events.active_count--;
    }
    return RGDS_OK;
}

rgds_status_t rgds_timer_rearm(
    rgds_timer_id_t id,
    uint64_t countdown_ticks,
    uint64_t interval_ticks) {
    if (!g_events.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (id == RGDS_TIMER_INVALID_ID || (countdown_ticks == 0u && interval_ticks == 0u)) {
        return RGDS_ERR_INVALID_ARG;
    }

    uint32_t idx = 0u;
    if (!rgds_decode_timer_id(id, &idx)) {
        return RGDS_ERR_BAD_STATE;
    }

    uint64_t now_ns = rgds_events_active_ns_locked();
    rgds_arm_slot(&g_events.timers[idx], now_ns, countdown_ticks, interval_ticks);
    return RGDS_OK;
}

uint32_t rgds_events_pump(void) {
    if (!g_events.initialized || g_events.suspended) {
        return 0u;
    }

    g_events.stats.pumped_calls++;
    uint64_t now_ns = rgds_events_active_ns_locked();
    uint32_t delivered = 0u;

    for (uint32_t i = 0u; i < RGDS_EVENTS_MAX_TIMERS; ++i) {
        rgds_timer_slot_t* slot = &g_events.timers[i];
        if (!slot->active || now_ns < slot->deadline_ns) {
            continue;
        }

        void* queue = slot->queue;
        uintptr_t msg = slot->msg;
        g_events.stats.expirations_total++;

        if (slot->interval_ticks == 0u) {
            slot->active = 0u;
            slot->generation = rgds_next_generation(slot->generation);
            slot->queue = NULL;
            slot->msg = 0u;
            if (g_events.active_count > 0u) {
                g_events.active_count--;
            }
        } else {
            uint64_t elapsed_ticks = rgds_events_ns_to_ticks(now_ns - slot->anchor_ns);
            uint64_t intervals = 1u;
            if (elapsed_ticks >= slot->next_offset_ticks) {
                intervals = (elapsed_ticks - slot->next_offset_ticks) / slot->interval_ticks + 1u;
            }
            if (intervals > 1u) {
                g_events.stats.coalesced_skips += (intervals - 1u);
            }
            slot->next_offset_ticks += intervals * slot->interval_ticks;
            slot->deadline_ns = rgds_add_sat_u64(
                slot->anchor_ns,
                rgds_events_ticks_to_ns(slot->next_offset_ticks));
            if (slot->deadline_ns <= now_ns && slot->deadline_ns < UINT64_MAX) {
                slot->next_offset_ticks += slot->interval_ticks;
                slot->deadline_ns = rgds_add_sat_u64(
                    slot->anchor_ns,
                    rgds_events_ticks_to_ns(slot->next_offset_ticks));
            }
        }

        if (g_events.deliver_fn != NULL &&
            g_events.deliver_fn(queue, msg, g_events.deliver_user_ctx) == 0) {
            g_events.stats.deliveries_succeeded++;
            delivered++;
        } else {
            g_events.stats.deliveries_dropped++;
        }
    }

    return delivered;
}

uint64_t rgds_events_next_deadline_ns(void) {
    if (!g_events.initialized || g_events.suspended || g_events.active_count == 0u) {
        return UINT64_MAX;
    }

    uint64_t earliest = UINT64_MAX;
    for (uint32_t i = 0u; i < RGDS_EVENTS_MAX_TIMERS; ++i) {
        if (g_events.timers[i].active && g_events.timers[i].deadline_ns < earliest) {
            earliest = g_events.timers[i].deadline_ns;
        }
    }
    return earliest;
}

void rgds_events_get_stats(rgds_events_stats_t* out_stats) {
    if (out_stats == NULL) {
        return;
    }
    *out_stats = g_events.stats;
    out_stats->active_timers = g_events.active_count;
}
