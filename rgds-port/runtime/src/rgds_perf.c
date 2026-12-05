#define _POSIX_C_SOURCE 200809L

#include "rgds_perf.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static rgds_perf_t g_perf_instance;
static rgds_perf_config_t g_perf_subsys_cfg;
static int g_perf_has_subsys_cfg = 0;
static int g_perf_initialized = 0;

static uint64_t perf_default_monotonic_ns(void* user_ctx) {
    (void)user_ctx;
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static uint64_t perf_now_ns(const rgds_perf_t* p) {
    if (p != NULL && p->clock_ns != NULL) {
        return p->clock_ns(p->clock_ctx);
    }
    return perf_default_monotonic_ns(NULL);
}

static uint64_t perf_elapsed(uint64_t before, uint64_t after) {
    return (after >= before) ? (after - before) : 0u;
}

static int perf_cadence_valid(uint32_t logic_hz, uint32_t present_hz) {
    if (logic_hz == 0u || logic_hz > 120u) {
        return 0;
    }
    if (present_hz != 20u && present_hz != 30u && present_hz != 60u) {
        return 0;
    }
    if (logic_hz == 20u && present_hz == 30u) {
        return 1;
    }
    if (present_hz < logic_hz) {
        return 0;
    }
    return (present_hz % logic_hz) == 0u;
}

static int perf_env_valid(rgds_perf_env_t env) {
    return env == RGDS_PERF_ENV_UNKNOWN ||
           env == RGDS_PERF_ENV_QEMU ||
           env == RGDS_PERF_ENV_DESKTOP ||
           env == RGDS_PERF_ENV_RGDS_PLUS;
}

static void perf_record_draw_interval(rgds_perf_t* p, uint64_t now, int canonical) {
    if (canonical) {
        p->canonical_draws++;
    } else {
        p->interpolated_draws++;
    }
    if (p->last_draw_ns != 0u && now >= p->last_draw_ns) {
        p->intervals_ns[p->interval_cursor] = now - p->last_draw_ns;
        p->interval_cursor = (p->interval_cursor + 1u) % RGDS_PERF_HISTORY_CAP;
        if (p->interval_count < RGDS_PERF_HISTORY_CAP) {
            p->interval_count++;
        }
    }
    p->last_draw_ns = now;
}

static void perf_record_swap_interval(rgds_perf_t* p, uint64_t now) {
    if (p->last_swap_ns != 0u && now >= p->last_swap_ns) {
        p->swap_intervals_ns[p->swap_interval_cursor] = now - p->last_swap_ns;
        p->swap_interval_cursor = (p->swap_interval_cursor + 1u) % RGDS_PERF_HISTORY_CAP;
        if (p->swap_interval_count < RGDS_PERF_HISTORY_CAP) {
            p->swap_interval_count++;
        }
    }
    p->last_swap_ns = now;
    p->swap_requests++;
}

static void perf_update_swap_lead(rgds_perf_t* p, uint64_t cost) {
    uint64_t sample = (cost > RGDS_PERF_MAX_SWAP_LEAD_NS) ? RGDS_PERF_MAX_SWAP_LEAD_NS : cost;
    if (!p->swap_lead_valid) {
        p->swap_lead_ns = sample;
        p->swap_lead_valid = 1;
    } else {
        p->swap_lead_ns = (3u * p->swap_lead_ns + sample + 2u) / 4u;
    }
    if (p->swap_lead_ns > RGDS_PERF_MAX_SWAP_LEAD_NS) {
        p->swap_lead_ns = RGDS_PERF_MAX_SWAP_LEAD_NS;
    }
}

static int perf_timed_wait(
    rgds_perf_t* p,
    const rgds_perf_ops_t* ops,
    void* user_ctx,
    uint64_t deadline) {
    uint64_t before = ops->now_ns(user_ctx);
    int ok = ops->wait_until(user_ctx, deadline);
    p->wait_ns += perf_elapsed(before, ops->now_ns(user_ctx));
    return ok;
}

rgds_perf_config_t rgds_perf_default_config(void) {
    rgds_perf_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.logic_hz = RGDS_PERF_LOGIC_20HZ_HZ;
    cfg.present_hz = RGDS_PERF_TARGET_FPS;
    cfg.target_width = RGDS_PERF_TARGET_WIDTH;
    cfg.target_height = RGDS_PERF_TARGET_HEIGHT;
    cfg.env = RGDS_PERF_ENV_UNKNOWN;
    return cfg;
}

rgds_status_t rgds_perf_init(
    rgds_perf_t* perf,
    const rgds_perf_config_t* cfg,
    uint64_t start_ns) {
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_perf_config_t effective = (cfg != NULL) ? *cfg : rgds_perf_default_config();
    if (effective.logic_hz == 0u) {
        effective.logic_hz = RGDS_PERF_LOGIC_20HZ_HZ;
    }
    if (effective.present_hz == 0u) {
        effective.present_hz = RGDS_PERF_TARGET_FPS;
    }
    if (effective.target_width == 0u) {
        effective.target_width = RGDS_PERF_TARGET_WIDTH;
    }
    if (effective.target_height == 0u) {
        effective.target_height = RGDS_PERF_TARGET_HEIGHT;
    }
    if (!perf_cadence_valid(effective.logic_hz, effective.present_hz)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!perf_env_valid(effective.env)) {
        return RGDS_ERR_INVALID_ARG;
    }

    memset(perf, 0, sizeof(*perf));
    perf->logic_hz = effective.logic_hz;
    perf->present_hz = effective.present_hz;
    perf->target_width = effective.target_width;
    perf->target_height = effective.target_height;
    perf->update_ns = UINT64_C(1000000000) / (uint64_t)effective.logic_hz;
    perf->env = effective.env;
    perf->clock_ns = effective.clock_ns;
    perf->wait_until = effective.wait_until;
    perf->clock_ctx = effective.clock_ctx;
    perf->next_update_ns = start_ns;
    perf->last_interp_alpha = 1.0;

    return RGDS_OK;
}

rgds_status_t rgds_perf_configure_cadence(
    rgds_perf_t* perf,
    uint32_t logic_hz,
    uint32_t present_hz) {
    if (perf == NULL || !perf_cadence_valid(logic_hz, present_hz)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (perf->logic_hz == logic_hz && perf->present_hz == present_hz) {
        return RGDS_OK;
    }
    perf->logic_hz = logic_hz;
    perf->present_hz = present_hz;
    perf->update_ns = UINT64_C(1000000000) / (uint64_t)logic_hz;
    perf->half_cadence = 0u;
    perf->last_draw_ns = 0u;
    perf->last_swap_ns = 0u;
    perf->interval_count = 0u;
    perf->interval_cursor = 0u;
    perf->swap_interval_count = 0u;
    perf->swap_interval_cursor = 0u;
    return RGDS_OK;
}

rgds_status_t rgds_perf_suspend_at(rgds_perf_t* perf, uint64_t now_ns) {
    (void)now_ns;
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (perf->suspended) {
        return RGDS_ERR_BAD_STATE;
    }
    perf->suspended = 1;
    perf->suspend_count++;
    perf->frame_active = 0;
    perf->last_draw_ns = 0u;
    perf->last_swap_ns = 0u;
    return RGDS_OK;
}

rgds_status_t rgds_perf_resume_at(rgds_perf_t* perf, uint64_t now_ns) {
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!perf->suspended) {
        return RGDS_ERR_BAD_STATE;
    }
    perf->suspended = 0;
    perf->resume_count++;
    perf->resume_at_ns = now_ns;
    perf->next_update_ns = now_ns;
    perf->resuming = 1;
    perf->half_cadence = 0u;
    perf->last_draw_ns = 0u;
    perf->last_swap_ns = 0u;
    perf->frame_active = 0;
    return RGDS_OK;
}

int rgds_perf_step(rgds_perf_t* perf, const rgds_perf_ops_t* ops, void* user_ctx) {
    if (perf == NULL || ops == NULL ||
        ops->now_ns == NULL || ops->wait_until == NULL ||
        ops->logic_and_record == NULL || ops->draw_pose == NULL ||
        ops->present == NULL) {
        return 0;
    }
    if (perf->suspended || perf->update_ns == 0u) {
        return 0;
    }

    uint64_t update_ns = perf->update_ns;
    uint64_t base = perf->next_update_ns;
    uint64_t now = ops->now_ns(user_ctx);

    if (perf->resuming) {
        if (now > base) {
            base = now;
        }
        perf->resuming = 0;
    } else if (now > base) {
        if (now - base >= update_ns) {
            perf->late_updates += (now - base) / update_ns;
        }
        base = now;
    } else if (!perf_timed_wait(perf, ops, user_ctx, base)) {
        return 0;
    }

    now = ops->now_ns(user_ctx);
    if (now > base) {
        base = now;
    }
    if (base > UINT64_MAX - update_ns) {
        return 0;
    }
    perf->next_update_ns = base + update_ns;

    uint64_t before = ops->now_ns(user_ctx);
    int ok = ops->logic_and_record(user_ctx);
    if (perf->resume_at_ns > before) {
        before = perf->resume_at_ns;
    }
    perf->record_ns += perf_elapsed(before, ops->now_ns(user_ctx));
    if (!ok) {
        return 0;
    }
    perf->logic_updates++;

    if (perf->resume_at_ns != 0u) {
        base = perf->resume_at_ns;
        perf->resume_at_ns = 0u;
        if (base > UINT64_MAX - update_ns) {
            return 0;
        }
        perf->next_update_ns = base + update_ns;
    }

    int canonical_only = (ops->canonical_only != NULL) ? ops->canonical_only(user_ctx) : 0;

    /* Special 20 Hz logic -> 30 Hz presentation cadence from frame_clock.c:
     * Over two 50 ms updates, deadlines are 33.33 ms, 66.67 ms, and 100 ms.
     * Unpresented canonical updates still advance game logic normally. */
    int thirty_over_twenty = (perf->logic_hz == 20u && perf->present_hz == 30u);
    uint32_t total_poses = thirty_over_twenty ? 3u : (perf->present_hz / perf->logic_hz);
    if (total_poses == 0u) {
        total_poses = 1u;
    }

    int hide_canonical = thirty_over_twenty && !perf->half_cadence && !canonical_only;
    uint32_t intermediate = thirty_over_twenty ? (perf->half_cadence ? 1u : 2u) : 0u;
    if (hide_canonical && ops->discard == NULL) {
        return 0;
    }
    if (thirty_over_twenty) {
        perf->half_cadence = canonical_only ? 0u : !perf->half_cadence;
    }

    for (uint32_t pose = 1u; pose <= total_poses; pose++) {
        uint64_t deadline = base + (update_ns * (uint64_t)pose + (uint64_t)(total_poses - 1u)) / (uint64_t)total_poses;
        now = ops->now_ns(user_ctx);

        if (pose < total_poses && thirty_over_twenty && pose != intermediate) {
            continue;
        }
        if (pose < total_poses && canonical_only) {
            perf->dropped_intermediates++;
            perf->suppressed_intermediates++;
            continue;
        }
        if (pose < total_poses && now >= deadline) {
            perf->dropped_intermediates++;
            perf->late_intermediates++;
            continue;
        }

        double alpha = (double)pose / (double)total_poses;
        before = now;
        ok = ops->draw_pose(user_ctx, pose, total_poses, alpha);
        now = ops->now_ns(user_ctx);
        perf->draw_ns += perf_elapsed(before, now);

        if (!ok) {
            if (pose < total_poses) {
                perf->dropped_intermediates++;
                perf->rejected_intermediates++;
                continue;
            }
            perf->failed_canonical++;
            return 0;
        }
        perf->last_interp_alpha = alpha;

        if (pose == total_poses && hide_canonical) {
            perf->canonical_draws++;
            perf->hidden_canonical++;
            ops->discard(user_ctx);
            continue;
        }

        if (now > deadline) {
            perf->draw_deadline_misses++;
        }
        perf_record_draw_interval(perf, now, pose == total_poses);

        uint64_t submit_at = (deadline > perf->swap_lead_ns) ? (deadline - perf->swap_lead_ns) : 0u;
        if (!perf_timed_wait(perf, ops, user_ctx, submit_at)) {
            return 0;
        }

        before = ops->now_ns(user_ctx);
        ok = ops->present(user_ctx);
        now = ops->now_ns(user_ctx);
        uint64_t cost = perf_elapsed(before, now);
        perf->swap_ns += cost;
        if (!ok) {
            return 0;
        }
        if (now > deadline) {
            perf->swap_deadline_misses++;
            perf->swap_late_ns += now - deadline;
        }
        perf_update_swap_lead(perf, cost);
        perf_record_swap_interval(perf, now);
    }

    /* A slow update must never speed up subsequent game logic. */
    now = ops->now_ns(user_ctx);
    if (now > perf->next_update_ns) {
        perf->overrun_updates++;
        perf->overrun_ns += now - perf->next_update_ns;
        perf->next_update_ns = now;
    }

    return 1;
}

rgds_status_t rgds_perf_begin_frame(rgds_perf_t* perf) {
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (perf->suspended) {
        return RGDS_ERR_BAD_STATE;
    }
    perf->frame_begin_ns = perf_now_ns(perf);
    perf->frame_active = 1;
    return RGDS_OK;
}

rgds_status_t rgds_perf_end_frame(rgds_perf_t* perf) {
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (perf->suspended || !perf->frame_active) {
        return RGDS_ERR_BAD_STATE;
    }
    uint64_t now = perf_now_ns(perf);
    uint64_t cost = perf_elapsed(perf->frame_begin_ns, now);
    perf->frame_active = 0;
    perf->draw_ns += cost;
    perf_record_draw_interval(perf, now, 1);
    perf_update_swap_lead(perf, cost);
    perf_record_swap_interval(perf, now);
    return RGDS_OK;
}

static int perf_cmp_u64(const void* a, const void* b) {
    uint64_t x = *(const uint64_t*)a;
    uint64_t y = *(const uint64_t*)b;
    return (x < y) ? -1 : (x > y);
}

static rgds_status_t perf_compute_percentiles(
    const uint64_t* values,
    size_t n,
    double* out_p95_ms,
    double* out_p99_ms) {
    if (values == NULL || out_p95_ms == NULL || out_p99_ms == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (n == 0u || n > RGDS_PERF_HISTORY_CAP) {
        return RGDS_ERR_BAD_STATE;
    }
    uint64_t ordered[RGDS_PERF_HISTORY_CAP];
    memcpy(ordered, values, n * sizeof(*ordered));
    qsort(ordered, n, sizeof(*ordered), perf_cmp_u64);
    size_t idx95 = (95u * n + 99u) / 100u - 1u;
    size_t idx99 = (99u * n + 99u) / 100u - 1u;
    *out_p95_ms = (double)ordered[idx95] / 1e6;
    *out_p99_ms = (double)ordered[idx99] / 1e6;
    return RGDS_OK;
}

rgds_status_t rgds_perf_draw_percentiles(
    const rgds_perf_t* perf,
    double* out_p95_ms,
    double* out_p99_ms) {
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    return perf_compute_percentiles(perf->intervals_ns, perf->interval_count, out_p95_ms, out_p99_ms);
}

rgds_status_t rgds_perf_swap_percentiles(
    const rgds_perf_t* perf,
    double* out_p95_ms,
    double* out_p99_ms) {
    if (perf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    return perf_compute_percentiles(
        perf->swap_intervals_ns,
        perf->swap_interval_count,
        out_p95_ms,
        out_p99_ms);
}

rgds_status_t rgds_perf_get_stats(const rgds_perf_t* perf, rgds_perf_stats_t* out_stats) {
    if (perf == NULL || out_stats == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    memset(out_stats, 0, sizeof(*out_stats));
    out_stats->env = perf->env;
    out_stats->logic_hz = perf->logic_hz;
    out_stats->present_hz = perf->present_hz;
    out_stats->target_width = perf->target_width;
    out_stats->target_height = perf->target_height;
    out_stats->update_ns = perf->update_ns;

    out_stats->logic_updates = perf->logic_updates;
    out_stats->canonical_draws = perf->canonical_draws;
    out_stats->interpolated_draws = perf->interpolated_draws;
    out_stats->swap_requests = perf->swap_requests;
    out_stats->dropped_intermediates = perf->dropped_intermediates;
    out_stats->late_updates = perf->late_updates;
    out_stats->failed_canonical = perf->failed_canonical;
    out_stats->suppressed_intermediates = perf->suppressed_intermediates;
    out_stats->late_intermediates = perf->late_intermediates;
    out_stats->rejected_intermediates = perf->rejected_intermediates;
    out_stats->hidden_canonical = perf->hidden_canonical;

    out_stats->record_ns = perf->record_ns;
    out_stats->draw_ns = perf->draw_ns;
    out_stats->wait_ns = perf->wait_ns;
    out_stats->swap_ns = perf->swap_ns;
    out_stats->draw_deadline_misses = perf->draw_deadline_misses;
    out_stats->swap_deadline_misses = perf->swap_deadline_misses;
    out_stats->swap_late_ns = perf->swap_late_ns;
    out_stats->overrun_updates = perf->overrun_updates;
    out_stats->overrun_ns = perf->overrun_ns;

    out_stats->swap_lead_ns = perf->swap_lead_ns;
    out_stats->swap_lead_valid = perf->swap_lead_valid;
    out_stats->last_interp_alpha = perf->last_interp_alpha;

    out_stats->suspend_count = perf->suspend_count;
    out_stats->resume_count = perf->resume_count;
    out_stats->suspended = perf->suspended;

    out_stats->draw_interval_count = perf->interval_count;
    out_stats->swap_interval_count = perf->swap_interval_count;
    out_stats->telemetry = perf->telemetry;
    return RGDS_OK;
}

void rgds_perf_record_batch(rgds_perf_t* perf, uint64_t count) {
    if (perf != NULL) {
        perf->telemetry.batches_submitted += count;
    }
}

void rgds_perf_record_state_change(rgds_perf_t* perf, uint64_t count) {
    if (perf != NULL) {
        perf->telemetry.state_changes += count;
    }
}

void rgds_perf_record_readback(rgds_perf_t* perf, uint64_t count) {
    if (perf != NULL) {
        perf->telemetry.readbacks += count;
    }
}

void rgds_perf_record_buffer_reuse(rgds_perf_t* perf, uint64_t count) {
    if (perf != NULL) {
        perf->telemetry.buffer_reuses += count;
    }
}

void rgds_perf_record_allocation(rgds_perf_t* perf, uint64_t count) {
    if (perf != NULL) {
        perf->telemetry.allocations += count;
    }
}

rgds_status_t rgds_perf_set_env(rgds_perf_t* perf, rgds_perf_env_t env) {
    if (perf == NULL || !perf_env_valid(env)) {
        return RGDS_ERR_INVALID_ARG;
    }
    perf->env = env;
    return RGDS_OK;
}

rgds_perf_env_t rgds_perf_get_env(const rgds_perf_t* perf) {
    if (perf == NULL) {
        return RGDS_PERF_ENV_UNKNOWN;
    }
    return perf->env;
}

const char* rgds_perf_env_str(rgds_perf_env_t env) {
    switch (env) {
    case RGDS_PERF_ENV_QEMU:
        return "qemu";
    case RGDS_PERF_ENV_DESKTOP:
        return "desktop";
    case RGDS_PERF_ENV_RGDS_PLUS:
        return "rgds-plus";
    case RGDS_PERF_ENV_UNKNOWN:
    default:
        return "unknown";
    }
}

int rgds_perf_is_physical_device(rgds_perf_env_t env) {
    return env == RGDS_PERF_ENV_RGDS_PLUS ? 1 : 0;
}

/* --------------------------------------------------------------------------
 * RGDS_SUBSYS_PERF vtable & subsystem lifecycle integration
 * -------------------------------------------------------------------------- */

static rgds_status_t perf_vtable_begin_frame(void* impl_ctx) {
    rgds_perf_t* p = (impl_ctx != NULL) ? (rgds_perf_t*)impl_ctx : &g_perf_instance;
    if (!g_perf_initialized && p == &g_perf_instance) {
        return RGDS_ERR_BAD_STATE;
    }
    return rgds_perf_begin_frame(p);
}

static rgds_status_t perf_vtable_end_frame(void* impl_ctx) {
    rgds_perf_t* p = (impl_ctx != NULL) ? (rgds_perf_t*)impl_ctx : &g_perf_instance;
    if (!g_perf_initialized && p == &g_perf_instance) {
        return RGDS_ERR_BAD_STATE;
    }
    return rgds_perf_end_frame(p);
}

static const rgds_perf_vtable_t g_perf_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_perf_vtable_t),
    .begin_frame = perf_vtable_begin_frame,
    .end_frame = perf_vtable_end_frame
};

static rgds_status_t perf_subsys_init(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    if (g_perf_initialized) {
        return RGDS_ERR_ALREADY_INIT;
    }
    const rgds_perf_config_t* cfg = (const rgds_perf_config_t*)impl_ctx;
    if (cfg == NULL && g_perf_has_subsys_cfg) {
        cfg = &g_perf_subsys_cfg;
    }
    uint64_t start = (cfg != NULL && cfg->clock_ns != NULL)
                         ? cfg->clock_ns(cfg->clock_ctx)
                         : perf_default_monotonic_ns(NULL);
    rgds_status_t st = rgds_perf_init(&g_perf_instance, cfg, start);
    if (st == RGDS_OK) {
        g_perf_initialized = 1;
    }
    return st;
}

static void perf_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    (void)runtime_ctx;
    memset(&g_perf_instance, 0, sizeof(g_perf_instance));
    g_perf_initialized = 0;
}

static rgds_status_t perf_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    (void)runtime_ctx;
    if (!g_perf_initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    return rgds_perf_suspend_at(&g_perf_instance, perf_now_ns(&g_perf_instance));
}

static rgds_status_t perf_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    (void)runtime_ctx;
    if (!g_perf_initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    return rgds_perf_resume_at(&g_perf_instance, perf_now_ns(&g_perf_instance));
}

static const rgds_subsystem_desc_t g_perf_subsys_desc = {
    .id = RGDS_SUBSYS_PERF,
    .name = "perf",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 0u,
    .deps = {0},
    .init = perf_subsys_init,
    .shutdown = perf_subsys_shutdown,
    .suspend = perf_subsys_suspend,
    .resume = perf_subsys_resume,
    .impl_ctx = NULL,
    .vtable = &g_perf_vtable
};

const rgds_subsystem_desc_t* rgds_perf_subsystem_descriptor(void) {
    return &g_perf_subsys_desc;
}

rgds_status_t rgds_perf_subsystem_register(rgds_runtime_ctx_t* ctx, const rgds_perf_config_t* cfg) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (cfg != NULL) {
        if (cfg->logic_hz != 0u && cfg->present_hz != 0u &&
            !perf_cadence_valid(cfg->logic_hz, cfg->present_hz)) {
            return RGDS_ERR_INVALID_ARG;
        }
        if (!perf_env_valid(cfg->env)) {
            return RGDS_ERR_INVALID_ARG;
        }
        g_perf_subsys_cfg = *cfg;
        g_perf_has_subsys_cfg = 1;
    } else {
        g_perf_has_subsys_cfg = 0;
    }
    return rgds_runtime_register_subsystem(ctx, &g_perf_subsys_desc);
}

rgds_perf_t* rgds_perf_global(void) {
    return g_perf_initialized ? &g_perf_instance : NULL;
}

int rgds_perf_is_initialized(void) {
    return g_perf_initialized;
}

int rgds_perf_is_suspended(void) {
    return g_perf_initialized ? g_perf_instance.suspended : 0;
}
