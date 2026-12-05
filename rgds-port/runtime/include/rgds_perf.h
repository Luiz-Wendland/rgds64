#ifndef RGDS_PERF_H
#define RGDS_PERF_H

#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime.h"
#include "rgds_runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * P2.9 Performance, Telemetry & 320x240 @ 60 FPS Frame Pacing (RGDS_SUBSYS_PERF)
 *
 * Reuses the oot-rgds-wt-unified frame_clock.c architecture:
 *  - Decoupled fixed game logic cadence (20 Hz = 50 ms OoT/MM, 30 Hz = 33.33 ms SM64)
 *  - 320x240 @ 60 FPS presentation target with interpolation alpha
 *  - Graceful intermediate pose drop under overrun (never speeds up logic)
 *  - Adaptive swap_lead_ns capped at 4 ms (4,000,000 ns)
 *  - Nearest-rank p95/p99 draw & swap interval percentiles (4096-sample ring)
 *  - Explicit environment tagging (QEMU vs Desktop vs physical RG DS Plus)
 * -------------------------------------------------------------------------- */

#define RGDS_PERF_TARGET_WIDTH      320u
#define RGDS_PERF_TARGET_HEIGHT     240u
#define RGDS_PERF_TARGET_FPS        60u

#define RGDS_PERF_LOGIC_20HZ_HZ     20u
#define RGDS_PERF_LOGIC_30HZ_HZ     30u
#define RGDS_PERF_LOGIC_20HZ_NS     UINT64_C(50000000)
#define RGDS_PERF_LOGIC_30HZ_NS     UINT64_C(33333333)
#define RGDS_PERF_MAX_SWAP_LEAD_NS  UINT64_C(4000000)
#define RGDS_PERF_HISTORY_CAP       4096u

typedef enum rgds_perf_env_e {
    RGDS_PERF_ENV_UNKNOWN = 0,
    RGDS_PERF_ENV_QEMU = 1,
    RGDS_PERF_ENV_DESKTOP = 2,
    RGDS_PERF_ENV_RGDS_PLUS = 3
} rgds_perf_env_t;

typedef uint64_t (*rgds_perf_clock_fn)(void* user_ctx);
typedef int (*rgds_perf_wait_fn)(void* user_ctx, uint64_t deadline_ns);

typedef struct rgds_perf_config_s {
    uint32_t logic_hz;       /* 20 (OoT/MM) or 30 (SM64), configurable per title */
    uint32_t present_hz;     /* 20, 30, or 60 (default 60) */
    uint32_t target_width;   /* default 320 */
    uint32_t target_height;  /* default 240 */
    rgds_perf_env_t env;     /* explicit measurement environment tag */
    rgds_perf_clock_fn clock_ns;   /* optional monotonic clock override */
    rgds_perf_wait_fn wait_until;  /* optional wait override */
    void* clock_ctx;
} rgds_perf_config_t;

typedef struct rgds_perf_ops_s {
    uint64_t (*now_ns)(void* user_ctx);
    int (*wait_until)(void* user_ctx, uint64_t deadline_ns);
    int (*logic_and_record)(void* user_ctx);
    int (*draw_pose)(
        void* user_ctx,
        uint32_t pose_num,
        uint32_t pose_den,
        double interp_alpha);
    int (*present)(void* user_ctx);
    int (*canonical_only)(void* user_ctx);
    void (*discard)(void* user_ctx);
} rgds_perf_ops_t;

typedef struct rgds_perf_telemetry_s {
    uint64_t batches_submitted;
    uint64_t state_changes;
    uint64_t readbacks;
    uint64_t buffer_reuses;
    uint64_t allocations;
} rgds_perf_telemetry_t;

typedef struct rgds_perf_stats_s {
    rgds_perf_env_t env;
    uint32_t logic_hz;
    uint32_t present_hz;
    uint32_t target_width;
    uint32_t target_height;
    uint64_t update_ns;

    uint64_t logic_updates;
    uint64_t canonical_draws;
    uint64_t interpolated_draws;
    uint64_t swap_requests;
    uint64_t dropped_intermediates;
    uint64_t late_updates;
    uint64_t failed_canonical;
    uint64_t suppressed_intermediates;
    uint64_t late_intermediates;
    uint64_t rejected_intermediates;
    uint64_t hidden_canonical;

    uint64_t record_ns;
    uint64_t draw_ns;
    uint64_t wait_ns;
    uint64_t swap_ns;
    uint64_t draw_deadline_misses;
    uint64_t swap_deadline_misses;
    uint64_t swap_late_ns;
    uint64_t overrun_updates;
    uint64_t overrun_ns;

    uint64_t swap_lead_ns;
    int swap_lead_valid;
    double last_interp_alpha;

    uint64_t suspend_count;
    uint64_t resume_count;
    int suspended;

    size_t draw_interval_count;
    size_t swap_interval_count;
    rgds_perf_telemetry_t telemetry;
} rgds_perf_stats_t;

typedef struct rgds_perf_s {
    uint32_t logic_hz;
    uint32_t present_hz;
    uint32_t target_width;
    uint32_t target_height;
    uint64_t update_ns;
    rgds_perf_env_t env;

    rgds_perf_clock_fn clock_ns;
    rgds_perf_wait_fn wait_until;
    void* clock_ctx;

    uint64_t next_update_ns;
    uint64_t last_draw_ns;
    uint64_t last_swap_ns;
    uint64_t resume_at_ns;
    uint32_t half_cadence;
    int resuming;

    uint64_t logic_updates;
    uint64_t canonical_draws;
    uint64_t interpolated_draws;
    uint64_t swap_requests;
    uint64_t dropped_intermediates;
    uint64_t late_updates;
    uint64_t failed_canonical;
    uint64_t suppressed_intermediates;
    uint64_t late_intermediates;
    uint64_t rejected_intermediates;
    uint64_t hidden_canonical;

    uint64_t record_ns;
    uint64_t draw_ns;
    uint64_t wait_ns;
    uint64_t swap_ns;
    uint64_t draw_deadline_misses;
    uint64_t swap_deadline_misses;
    uint64_t swap_late_ns;
    uint64_t overrun_updates;
    uint64_t overrun_ns;

    uint64_t swap_lead_ns;
    int swap_lead_valid;

    uint64_t intervals_ns[RGDS_PERF_HISTORY_CAP];
    size_t interval_count;
    size_t interval_cursor;

    uint64_t swap_intervals_ns[RGDS_PERF_HISTORY_CAP];
    size_t swap_interval_count;
    size_t swap_interval_cursor;

    double last_interp_alpha;
    uint64_t frame_begin_ns;
    int frame_active;

    uint64_t suspend_count;
    uint64_t resume_count;
    int suspended;

    rgds_perf_telemetry_t telemetry;
} rgds_perf_t;

/* Default configuration helper (20 Hz logic, 320x240 @ 60 Hz presentation). */
rgds_perf_config_t rgds_perf_default_config(void);

/* Standalone instance lifecycle & pacing API */
rgds_status_t rgds_perf_init(rgds_perf_t* perf, const rgds_perf_config_t* cfg, uint64_t start_ns);
rgds_status_t rgds_perf_configure_cadence(rgds_perf_t* perf, uint32_t logic_hz, uint32_t present_hz);
rgds_status_t rgds_perf_suspend_at(rgds_perf_t* perf, uint64_t now_ns);
rgds_status_t rgds_perf_resume_at(rgds_perf_t* perf, uint64_t now_ns);
int rgds_perf_step(rgds_perf_t* perf, const rgds_perf_ops_t* ops, void* user_ctx);

/* Frame-bracketing API (also exposed via rgds_perf_vtable_t) */
rgds_status_t rgds_perf_begin_frame(rgds_perf_t* perf);
rgds_status_t rgds_perf_end_frame(rgds_perf_t* perf);

/* Percentiles & stats */
rgds_status_t rgds_perf_draw_percentiles(const rgds_perf_t* perf, double* out_p95_ms, double* out_p99_ms);
rgds_status_t rgds_perf_swap_percentiles(const rgds_perf_t* perf, double* out_p95_ms, double* out_p99_ms);
rgds_status_t rgds_perf_get_stats(const rgds_perf_t* perf, rgds_perf_stats_t* out_stats);

/* Telemetry counters */
void rgds_perf_record_batch(rgds_perf_t* perf, uint64_t count);
void rgds_perf_record_state_change(rgds_perf_t* perf, uint64_t count);
void rgds_perf_record_readback(rgds_perf_t* perf, uint64_t count);
void rgds_perf_record_buffer_reuse(rgds_perf_t* perf, uint64_t count);
void rgds_perf_record_allocation(rgds_perf_t* perf, uint64_t count);

/* Environment tagging helpers */
rgds_status_t rgds_perf_set_env(rgds_perf_t* perf, rgds_perf_env_t env);
rgds_perf_env_t rgds_perf_get_env(const rgds_perf_t* perf);
const char* rgds_perf_env_str(rgds_perf_env_t env);
int rgds_perf_is_physical_device(rgds_perf_env_t env);

/* Global / RGDS_SUBSYS_PERF runtime integration */
rgds_status_t rgds_perf_subsystem_register(rgds_runtime_ctx_t* ctx, const rgds_perf_config_t* cfg);
const rgds_subsystem_desc_t* rgds_perf_subsystem_descriptor(void);
rgds_perf_t* rgds_perf_global(void);
int rgds_perf_is_initialized(void);
int rgds_perf_is_suspended(void);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_PERF_H */
