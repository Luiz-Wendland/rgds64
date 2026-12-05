#ifndef RGDS_MENU_OVERLAY_H
#define RGDS_MENU_OVERLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime.h"
#include "rgds_runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * Menu & Settings Constants (Game-Agnostic Shared Core)
 * -------------------------------------------------------------------------- */

#define RGDS_MENU_WIDTH             320
#define RGDS_MENU_HEIGHT            240
#define RGDS_MENU_VISIBLE_ROWS      3u
#define RGDS_MENU_MAX_GAME_OPTIONS  32u
#define RGDS_MENU_MAX_TOTAL_ROWS    (RGDS_OPT_CORE_COUNT + RGDS_MENU_MAX_GAME_OPTIONS)
#define RGDS_MENU_KEY_MAX           48u
#define RGDS_MENU_LABEL_MAX         48u
#define RGDS_MENU_DETAIL_MAX        32u
#define RGDS_MENU_HELP_MAX          128u
#define RGDS_MENU_CONFIG_MAGIC      UINT32_C(0x52474D43) /* "RGMC" */
#define RGDS_MENU_CONFIG_VERSION    1u

typedef enum rgds_menu_category_e {
    RGDS_MENU_CAT_GRAPHICS = 0,
    RGDS_MENU_CAT_PERFORMANCE = 1,
    RGDS_MENU_CAT_AUDIO = 2,
    RGDS_MENU_CAT_CONTROLS = 3,
    RGDS_MENU_CAT_SAVES = 4,
    RGDS_MENU_CAT_INTERFACE = 5,
    RGDS_MENU_CAT_OPTIONAL_FIXES = 6,
    RGDS_MENU_CAT_TECHNICAL_INFO = 7,
    RGDS_MENU_CAT_COUNT = 8
} rgds_menu_category_t;

typedef enum rgds_core_option_e {
    RGDS_OPT_RESOLUTION = 0,
    RGDS_OPT_DITHER = 1,
    RGDS_OPT_FILTER_MODE = 2,
    RGDS_OPT_FILTER_INTENSITY = 3,
    RGDS_OPT_FPS_CAP = 4,
    RGDS_OPT_PERF_OVERLAY = 5,
    RGDS_OPT_VOL_MASTER = 6,
    RGDS_OPT_VOL_MUSIC = 7,
    RGDS_OPT_VOL_SFX = 8,
    RGDS_OPT_DEADZONE = 9,
    RGDS_OPT_SENSITIVITY = 10,
    RGDS_OPT_AUTOSAVE = 11,
    RGDS_OPT_AUTOSAVE_INTERVAL = 12,
    RGDS_OPT_AUTOSAVE_ON_EXIT = 13,
    RGDS_OPT_LANGUAGE = 14,
    RGDS_OPT_TOP_HUD = 15,
    RGDS_OPT_SHOW_TECH_INFO = 16,
    RGDS_OPT_CORE_COUNT = 17
} rgds_core_option_t;

#define RGDS_CAP(opt) (UINT64_C(1) << (uint32_t)(opt))
#define RGDS_CAP_ALL  ((UINT64_C(1) << RGDS_OPT_CORE_COUNT) - UINT64_C(1))

#define RGDS_CAP_RESOLUTION        RGDS_CAP(RGDS_OPT_RESOLUTION)
#define RGDS_CAP_DITHER            RGDS_CAP(RGDS_OPT_DITHER)
#define RGDS_CAP_FILTER_MODE       RGDS_CAP(RGDS_OPT_FILTER_MODE)
#define RGDS_CAP_FILTER_INTENSITY  RGDS_CAP(RGDS_OPT_FILTER_INTENSITY)
#define RGDS_CAP_FPS_CAP           RGDS_CAP(RGDS_OPT_FPS_CAP)
#define RGDS_CAP_PERF_OVERLAY      RGDS_CAP(RGDS_OPT_PERF_OVERLAY)
#define RGDS_CAP_AUDIO_VOLUME      (RGDS_CAP(RGDS_OPT_VOL_MASTER) | RGDS_CAP(RGDS_OPT_VOL_MUSIC) | RGDS_CAP(RGDS_OPT_VOL_SFX))
#define RGDS_CAP_CONTROLS          (RGDS_CAP(RGDS_OPT_DEADZONE) | RGDS_CAP(RGDS_OPT_SENSITIVITY))
#define RGDS_CAP_SAVES             (RGDS_CAP(RGDS_OPT_AUTOSAVE) | RGDS_CAP(RGDS_OPT_AUTOSAVE_INTERVAL) | RGDS_CAP(RGDS_OPT_AUTOSAVE_ON_EXIT))
#define RGDS_CAP_INTERFACE         (RGDS_CAP(RGDS_OPT_LANGUAGE) | RGDS_CAP(RGDS_OPT_TOP_HUD))
#define RGDS_CAP_TECH_INFO         RGDS_CAP(RGDS_OPT_SHOW_TECH_INFO)

typedef enum rgds_visual_filter_mode_e {
    RGDS_FILTER_NONE = 0,
    RGDS_FILTER_SCANLINES = 1,
    RGDS_FILTER_LIGHT_CRT = 2
} rgds_visual_filter_mode_t;

typedef enum rgds_menu_action_e {
    RGDS_MENU_ACT_NONE = 0,
    RGDS_MENU_ACT_APPLY = 1,
    RGDS_MENU_ACT_CANCEL = 2,
    RGDS_MENU_ACT_DEFAULTS = 3,
    RGDS_MENU_ACT_VANILLA = 4
} rgds_menu_action_t;

typedef enum rgds_menu_event_id_e {
    RGDS_MENU_EVT_OPEN = 1,
    RGDS_MENU_EVT_CLOSE = 2,
    RGDS_MENU_EVT_CAT_PREV = 3,
    RGDS_MENU_EVT_CAT_NEXT = 4,
    RGDS_MENU_EVT_ROW_PREV = 5,
    RGDS_MENU_EVT_ROW_NEXT = 6,
    RGDS_MENU_EVT_VAL_DEC = 7,
    RGDS_MENU_EVT_VAL_INC = 8,
    RGDS_MENU_EVT_APPLY = 9,
    RGDS_MENU_EVT_CANCEL = 10,
    RGDS_MENU_EVT_DEFAULTS = 11,
    RGDS_MENU_EVT_VANILLA = 12,
    RGDS_MENU_EVT_TOGGLE_OVERLAY = 13
} rgds_menu_event_id_t;

typedef enum rgds_menu_error_e {
    RGDS_MENU_ERR_NONE = 0,
    RGDS_MENU_ERR_INVALID_CANDIDATE = 1,
    RGDS_MENU_ERR_SAVE_FAILED = 2
} rgds_menu_error_t;

typedef struct rgds_menu_settings_s {
    int32_t core_values[RGDS_OPT_CORE_COUNT];
    int32_t game_values[RGDS_MENU_MAX_GAME_OPTIONS];
} rgds_menu_settings_t;

typedef bool (*rgds_menu_option_validate_fn)(int32_t value, void* user_ctx);
typedef void (*rgds_menu_option_commit_fn)(int32_t value, void* user_ctx);
typedef bool (*rgds_menu_apply_fn)(const rgds_menu_settings_t* candidate, void* user_ctx);

typedef struct rgds_menu_game_option_desc_s {
    const char* key;
    const char* label;
    const char* help;
    rgds_menu_category_t category;
    int32_t min_value;
    int32_t max_value;
    int32_t step;
    int32_t default_value;
    int32_t vanilla_value;
    const char* const* value_labels;
    size_t value_label_count;
    rgds_menu_option_validate_fn validate;
    rgds_menu_option_commit_fn commit;
    void* user_ctx;
} rgds_menu_game_option_desc_t;

typedef struct rgds_menu_game_option_slot_s {
    bool active;
    char key[RGDS_MENU_KEY_MAX];
    char label[RGDS_MENU_LABEL_MAX];
    char help[RGDS_MENU_HELP_MAX];
    rgds_menu_category_t category;
    int32_t min_value;
    int32_t max_value;
    int32_t step;
    int32_t default_value;
    int32_t vanilla_value;
    const char* const* value_labels;
    size_t value_label_count;
    rgds_menu_option_validate_fn validate;
    rgds_menu_option_commit_fn commit;
    void* user_ctx;
} rgds_menu_game_option_slot_t;

typedef struct rgds_menu_row_s {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    bool is_game_option;
    int32_t option_id;
    int32_t value;
    char label[RGDS_MENU_LABEL_MAX];
    char detail[RGDS_MENU_DETAIL_MAX];
    char help[RGDS_MENU_HELP_MAX];
} rgds_menu_row_t;

/* --------------------------------------------------------------------------
 * 1 Hz Performance Overlay Telemetry Types
 * -------------------------------------------------------------------------- */

#define RGDS_PERF_OVERLAY_MAX_CORES 8u
#define RGDS_PERF_OVERLAY_W         216
#define RGDS_PERF_OVERLAY_H         148
#define RGDS_PERF_OVERLAY_ROWS      16u
#define RGDS_PERF_OVERLAY_COLS      35u

typedef struct rgds_perf_telemetry_input_s {
    uint64_t now_ns;
    uint64_t logic_ticks;
    uint64_t rendered_frames;
    uint64_t swapped_frames;
    double frame_time_ms;
    uint32_t audio_underruns;
    uint32_t audio_drops;
    bool audio_valid;
} rgds_perf_telemetry_input_t;

typedef struct rgds_perf_sysfs_paths_s {
    const char* proc_stat;
    const char* proc_meminfo;
    const char* proc_self_status;
    const char* cpufreq_glob;
    const char* thermal_glob;
    const char* devfreq_glob;
    const char* fdinfo_glob;
} rgds_perf_sysfs_paths_t;

typedef struct rgds_perf_snapshot_s {
    uint64_t sample_ns;
    bool valid;

    /* Frame & logic cadence */
    double fps;
    double swap_hz;
    double frame_time_ms;
    double logic_hz;

    /* CPU usage & frequencies */
    bool cpu_total_available;
    double cpu_total_pct;
    uint32_t cpu_core_count;
    bool cpu_core_available[RGDS_PERF_OVERLAY_MAX_CORES];
    double cpu_core_pct[RGDS_PERF_OVERLAY_MAX_CORES];
    uint32_t cpu_freq_count;
    uint64_t cpu_freq_khz[RGDS_PERF_OVERLAY_MAX_CORES];

    /* Temperatures */
    bool cpu_temp_available;
    double cpu_temp_c;
    bool gpu_temp_available;
    double gpu_temp_c;

    /* RAM */
    bool ram_available;
    double ram_used_mib;
    double ram_total_mib;
    double process_rss_mib;

    /* Audio */
    bool audio_valid;
    uint32_t audio_underruns;
    uint32_t audio_drops;

    /* GPU: frequency and utilization are strictly separated.
     * gpu_util_available is true ONLY when GPU_ACTIVE or a real Panfrost
     * devfreq/sysfs busy counter is present; never derived from gpu_freq_hz. */
    bool gpu_freq_available;
    uint64_t gpu_freq_hz;
    bool gpu_util_available;
    double gpu_util_pct;
} rgds_perf_snapshot_t;

typedef struct rgds_perf_cpu_raw_s {
    uint64_t ticks[8];
    bool valid;
} rgds_perf_cpu_raw_t;

typedef struct rgds_perf_overlay_state_s {
    bool enabled;
    bool have_prev;
    bool have_snapshot;
    uint64_t prev_sample_ns;
    uint64_t prev_logic_ticks;
    uint64_t prev_rendered_frames;
    uint64_t prev_swapped_frames;
    rgds_perf_cpu_raw_t prev_cpu_total;
    rgds_perf_cpu_raw_t prev_cpu_cores[RGDS_PERF_OVERLAY_MAX_CORES];
    uint64_t sample_count;
    rgds_perf_sysfs_paths_t paths;
    rgds_perf_snapshot_t snapshot;
} rgds_perf_overlay_state_t;

/* --------------------------------------------------------------------------
 * Menu & Overlay Context
 * -------------------------------------------------------------------------- */

typedef struct rgds_menu_ctx_s {
    bool initialized;
    bool open;
    bool dirty;
    rgds_menu_category_t category;
    uint32_t selected_row;
    uint32_t scroll_offset;
    rgds_menu_error_t last_error;

    uint64_t capabilities;
    rgds_menu_settings_t live;
    rgds_menu_settings_t draft;

    rgds_menu_option_validate_fn core_validators[RGDS_OPT_CORE_COUNT];
    rgds_menu_option_commit_fn core_commits[RGDS_OPT_CORE_COUNT];
    void* core_user_ctx[RGDS_OPT_CORE_COUNT];

    uint32_t game_option_count;
    rgds_menu_game_option_slot_t game_options[RGDS_MENU_MAX_GAME_OPTIONS];

    char save_dir[512];
    rgds_menu_apply_fn default_apply_fn;
    void* default_apply_ctx;

    rgds_perf_overlay_state_t perf;
    uint32_t overlay_render_count;
} rgds_menu_ctx_t;

/* --------------------------------------------------------------------------
 * Lifecycle & Subsystem Registration (RGDS_SUBSYS_MENU)
 * -------------------------------------------------------------------------- */

rgds_status_t rgds_menu_init(rgds_menu_ctx_t* ctx);
void rgds_menu_shutdown(rgds_menu_ctx_t* ctx);

rgds_status_t rgds_menu_subsystem_register(
    rgds_runtime_ctx_t* runtime,
    rgds_menu_ctx_t* menu_ctx);
const rgds_subsystem_desc_t* rgds_menu_subsystem_descriptor(rgds_menu_ctx_t* menu_ctx);

/* --------------------------------------------------------------------------
 * Categories, Capabilities, Presets, & Per-Game Extension Registration
 * -------------------------------------------------------------------------- */

const char* rgds_menu_category_name(rgds_menu_category_t cat);
const char* rgds_menu_core_option_key(rgds_core_option_t opt);
const char* rgds_menu_core_option_label(rgds_core_option_t opt);

void rgds_menu_set_capabilities(rgds_menu_ctx_t* ctx, uint64_t caps);
uint64_t rgds_menu_get_capabilities(const rgds_menu_ctx_t* ctx);

rgds_status_t rgds_menu_register_core_hooks(
    rgds_menu_ctx_t* ctx,
    rgds_core_option_t opt,
    rgds_menu_option_validate_fn validate,
    rgds_menu_option_commit_fn commit,
    void* user_ctx);

rgds_status_t rgds_menu_register_game_option(
    rgds_menu_ctx_t* ctx,
    const rgds_menu_game_option_desc_t* desc,
    int32_t* out_option_id);

rgds_status_t rgds_menu_get_core_option(
    const rgds_menu_ctx_t* ctx,
    rgds_core_option_t opt,
    int32_t* out_value);
rgds_status_t rgds_menu_set_core_option(
    rgds_menu_ctx_t* ctx,
    rgds_core_option_t opt,
    int32_t value);

rgds_status_t rgds_menu_get_game_option(
    const rgds_menu_ctx_t* ctx,
    int32_t option_id,
    int32_t* out_value);
rgds_status_t rgds_menu_set_game_option(
    rgds_menu_ctx_t* ctx,
    int32_t option_id,
    int32_t value);

void rgds_menu_defaults(const rgds_menu_ctx_t* ctx, rgds_menu_settings_t* out_settings);
void rgds_menu_vanilla(const rgds_menu_ctx_t* ctx, rgds_menu_settings_t* out_settings);
bool rgds_menu_resolution_size(int32_t preset, int32_t* out_w, int32_t* out_h);
uint32_t rgds_menu_fps_preset(int32_t preset);

/* Shared visual filters (Scanlines & Light CRT) */
rgds_status_t rgds_menu_apply_visual_filter(
    uint8_t* rgba,
    int32_t width,
    int32_t height,
    rgds_visual_filter_mode_t mode,
    int32_t intensity_level);

/* --------------------------------------------------------------------------
 * Navigation, Touch, Validation & Atomic Persistence (via rgds_save)
 * -------------------------------------------------------------------------- */

void rgds_menu_open(rgds_menu_ctx_t* ctx);
void rgds_menu_close(rgds_menu_ctx_t* ctx);
bool rgds_menu_is_open(const rgds_menu_ctx_t* ctx);

size_t rgds_menu_get_rows(
    const rgds_menu_ctx_t* ctx,
    rgds_menu_row_t* out_rows,
    size_t max_rows);

bool rgds_menu_validate_candidate(
    const rgds_menu_ctx_t* ctx,
    const rgds_menu_settings_t* candidate);

rgds_status_t rgds_menu_apply_and_save(
    rgds_menu_ctx_t* ctx,
    const char* save_dir,
    rgds_menu_apply_fn apply_fn,
    void* apply_ctx);

rgds_status_t rgds_menu_nav(
    rgds_menu_ctx_t* ctx,
    int32_t cat_delta,
    int32_t row_delta,
    int32_t val_delta,
    rgds_menu_action_t action,
    const char* save_dir,
    rgds_menu_apply_fn apply_fn,
    void* apply_ctx);

rgds_status_t rgds_menu_tap(
    rgds_menu_ctx_t* ctx,
    int32_t x,
    int32_t y,
    const char* save_dir,
    rgds_menu_apply_fn apply_fn,
    void* apply_ctx);

rgds_status_t rgds_menu_save(const rgds_menu_ctx_t* ctx, const char* save_dir);
rgds_status_t rgds_menu_load(
    rgds_menu_ctx_t* ctx,
    const char* save_dir,
    bool* out_recovered_from_bak);

rgds_status_t rgds_menu_draw(
    const rgds_menu_ctx_t* ctx,
    uint8_t* rgba_320x240,
    size_t buf_bytes);

/* --------------------------------------------------------------------------
 * 1 Hz Performance Overlay API
 * -------------------------------------------------------------------------- */

void rgds_perf_overlay_set_enabled(rgds_menu_ctx_t* ctx, bool enabled);
bool rgds_perf_overlay_is_enabled(const rgds_menu_ctx_t* ctx);
void rgds_perf_overlay_set_sysfs_paths(
    rgds_menu_ctx_t* ctx,
    const rgds_perf_sysfs_paths_t* paths);

rgds_status_t rgds_perf_overlay_sample(
    rgds_menu_ctx_t* ctx,
    const rgds_perf_telemetry_input_t* input,
    rgds_perf_snapshot_t* out_snapshot);

const rgds_perf_snapshot_t* rgds_perf_overlay_get_snapshot(const rgds_menu_ctx_t* ctx);

size_t rgds_perf_overlay_format_snapshot(
    const rgds_perf_snapshot_t* snap,
    char lines[][RGDS_PERF_OVERLAY_COLS + 1],
    size_t max_lines);

rgds_status_t rgds_perf_overlay_render_rgba(
    const rgds_perf_snapshot_t* snap,
    uint8_t* rgba,
    int32_t width,
    int32_t height);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_MENU_OVERLAY_H */
