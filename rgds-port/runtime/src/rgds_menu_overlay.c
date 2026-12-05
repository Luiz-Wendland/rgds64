#define _POSIX_C_SOURCE 200809L

#include "rgds_menu_overlay.h"
#include "rgds_save.h"

#include <ctype.h>
#include <errno.h>
#include <glob.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NS_PER_SEC UINT64_C(1000000000)

/* --------------------------------------------------------------------------
 * Static Metadata for 8 Shared Categories & Game-Agnostic Core Options
 * -------------------------------------------------------------------------- */

static const char* const g_category_names[RGDS_MENU_CAT_COUNT] = {
    "GRAPHICS",
    "PERFORMANCE",
    "AUDIO",
    "CONTROLS",
    "SAVES",
    "INTERFACE",
    "OPTIONAL FIXES",
    "TECHNICAL INFO"
};

typedef struct core_opt_meta_s {
    const char* key;
    const char* label;
    const char* help;
    rgds_menu_category_t category;
    int32_t min_val;
    int32_t max_val;
    int32_t step;
    int32_t default_val;
    int32_t vanilla_val;
} core_opt_meta_t;

static const core_opt_meta_t g_core_meta[RGDS_OPT_CORE_COUNT] = {
    [RGDS_OPT_RESOLUTION] = {
        "resolution", "INTERNAL RESOLUTION",
        "CHOOSE RENDER RESOLUTION PRESET.",
        RGDS_MENU_CAT_GRAPHICS, 0, 3, 1, 2, 0
    },
    [RGDS_OPT_DITHER] = {
        "dithering", "RDP DITHERING",
        "ENABLE RDP DITHERING FOR AUTHENTIC IMAGE.",
        RGDS_MENU_CAT_GRAPHICS, 0, 1, 1, 1, 1
    },
    [RGDS_OPT_FILTER_MODE] = {
        "filter_mode", "VISUAL FILTER",
        "SELECT PRESENTATION FILTER (NONE, SCANLINES, CRT).",
        RGDS_MENU_CAT_GRAPHICS, 0, 2, 1, 0, 0
    },
    [RGDS_OPT_FILTER_INTENSITY] = {
        "filter_intensity", "FILTER INTENSITY",
        "ADJUST SCANLINE OR LIGHT CRT FILTER STRENGTH.",
        RGDS_MENU_CAT_GRAPHICS, 0, 4, 1, 2, 0
    },
    [RGDS_OPT_FPS_CAP] = {
        "fps_cap", "FRAME RATE CAP",
        "LIMIT PRESENTATION RATE. LOGIC TIMING UNCHANGED.",
        RGDS_MENU_CAT_PERFORMANCE, 0, 2, 1, 2, 0
    },
    [RGDS_OPT_PERF_OVERLAY] = {
        "perf_overlay", "1 HZ PERF OVERLAY",
        "SHOW 1 HZ TELEMETRY OVERLAY ON SCREEN.",
        RGDS_MENU_CAT_PERFORMANCE, 0, 1, 1, 0, 0
    },
    [RGDS_OPT_VOL_MASTER] = {
        "vol_master", "MASTER VOLUME",
        "OVERALL AUDIO OUTPUT VOLUME.",
        RGDS_MENU_CAT_AUDIO, 0, 100, 10, 100, 100
    },
    [RGDS_OPT_VOL_MUSIC] = {
        "vol_music", "MUSIC VOLUME",
        "BACKGROUND MUSIC VOLUME.",
        RGDS_MENU_CAT_AUDIO, 0, 100, 10, 100, 100
    },
    [RGDS_OPT_VOL_SFX] = {
        "vol_sfx", "SFX VOLUME",
        "SOUND EFFECTS VOLUME.",
        RGDS_MENU_CAT_AUDIO, 0, 100, 10, 100, 100
    },
    [RGDS_OPT_DEADZONE] = {
        "deadzone", "STICK DEADZONE",
        "ANALOG STICK CENTER DEADZONE.",
        RGDS_MENU_CAT_CONTROLS, 0, 40, 4, 12, 12
    },
    [RGDS_OPT_SENSITIVITY] = {
        "sensitivity", "ANALOG SENSITIVITY",
        "ANALOG STICK RESPONSE SENSITIVITY.",
        RGDS_MENU_CAT_CONTROLS, 50, 150, 10, 100, 100
    },
    [RGDS_OPT_AUTOSAVE] = {
        "autosave", "AUTOSAVE",
        "ENABLE PERIODIC SAFE-GATE AUTOSAVES.",
        RGDS_MENU_CAT_SAVES, 0, 1, 1, 0, 0
    },
    [RGDS_OPT_AUTOSAVE_INTERVAL] = {
        "autosave_interval", "AUTOSAVE INTERVAL",
        "SECONDS BETWEEN AUTOSAVE ATTEMPTS.",
        RGDS_MENU_CAT_SAVES, 30, 3600, 30, 120, 120
    },
    [RGDS_OPT_AUTOSAVE_ON_EXIT] = {
        "autosave_on_exit", "AUTOSAVE ON EXIT",
        "SAVE ON CLEAN EXIT WHEN GATE PASSES.",
        RGDS_MENU_CAT_SAVES, 0, 1, 1, 0, 0
    },
    [RGDS_OPT_LANGUAGE] = {
        "language", "LANGUAGE",
        "SELECT MENU LANGUAGE (EN / PT-BR).",
        RGDS_MENU_CAT_INTERFACE, 0, 1, 1, 0, 0
    },
    [RGDS_OPT_TOP_HUD] = {
        "top_hud", "TOP SCREEN HUD",
        "CHOOSE FULL, REDUCED, OR OFF TOP HUD.",
        RGDS_MENU_CAT_INTERFACE, 0, 2, 1, 2, 2
    },
    [RGDS_OPT_SHOW_TECH_INFO] = {
        "show_tech_info", "DETAILED TELEMETRY",
        "SHOW SYSTEM AND HARDWARE DETAILS.",
        RGDS_MENU_CAT_TECHNICAL_INFO, 0, 1, 1, 1, 0
    }
};

static const int32_t g_res_widths[4] = { 320, 480, 640, 1024 };
static const int32_t g_res_heights[4] = { 240, 360, 480, 768 };
static const char* const g_res_labels[4] = { "320X240", "480X360", "640X480", "1024X768" };
static const uint32_t g_fps_rates[3] = { 20u, 30u, 60u };
static const char* const g_fps_labels[3] = { "20 FPS", "30 FPS", "60 FPS" };
static const char* const g_filter_labels[3] = { "NONE", "SCANLINES", "LIGHT CRT" };
static const char* const g_intensity_labels[5] = { "0%", "25%", "50%", "75%", "100%" };
static const char* const g_hud_labels[3] = { "OFF", "REDUCED", "FULL" };
static const char* const g_lang_labels[2] = { "EN", "PT-BR" };

static void copy_str(char* dst, size_t cap, const char* src) {
    if (dst == NULL || cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1u;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static bool core_value_valid(rgds_core_option_t opt, int32_t val) {
    if (opt < 0 || opt >= RGDS_OPT_CORE_COUNT) {
        return false;
    }
    const core_opt_meta_t* m = &g_core_meta[opt];
    if (val < m->min_val || val > m->max_val) {
        return false;
    }
    if (m->step > 1 && ((val - m->min_val) % m->step) != 0) {
        return false;
    }
    return true;
}

static bool game_value_valid(const rgds_menu_game_option_slot_t* slot, int32_t val) {
    if (slot == NULL || !slot->active) {
        return false;
    }
    if (val < slot->min_value || val > slot->max_value) {
        return false;
    }
    if (slot->step > 1 && ((val - slot->min_value) % slot->step) != 0) {
        return false;
    }
    return true;
}

static int32_t step_range(int32_t cur, int32_t lo, int32_t hi, int32_t step, int32_t dir) {
    if (step <= 0) {
        step = 1;
    }
    int32_t span = (hi - lo) / step + 1;
    if (span <= 1) {
        return lo;
    }
    int32_t idx = (cur - lo) / step;
    if (idx < 0 || idx >= span) {
        idx = 0;
    }
    idx = (idx + (dir > 0 ? 1 : (span - 1))) % span;
    return lo + idx * step;
}

static void format_core_detail(rgds_core_option_t opt, int32_t val, char* out, size_t cap) {
    if (!core_value_valid(opt, val)) {
        copy_str(out, cap, "INVALID");
        return;
    }
    switch (opt) {
    case RGDS_OPT_RESOLUTION:
        copy_str(out, cap, g_res_labels[val]);
        break;
    case RGDS_OPT_FILTER_MODE:
        copy_str(out, cap, g_filter_labels[val]);
        break;
    case RGDS_OPT_FILTER_INTENSITY:
        copy_str(out, cap, g_intensity_labels[val]);
        break;
    case RGDS_OPT_FPS_CAP:
        copy_str(out, cap, g_fps_labels[val]);
        break;
    case RGDS_OPT_TOP_HUD:
        copy_str(out, cap, g_hud_labels[val]);
        break;
    case RGDS_OPT_LANGUAGE:
        copy_str(out, cap, g_lang_labels[val]);
        break;
    case RGDS_OPT_VOL_MASTER:
    case RGDS_OPT_VOL_MUSIC:
    case RGDS_OPT_VOL_SFX:
    case RGDS_OPT_DEADZONE:
    case RGDS_OPT_SENSITIVITY:
        snprintf(out, cap, "%d%%", val);
        break;
    case RGDS_OPT_AUTOSAVE_INTERVAL:
        snprintf(out, cap, "%dS", val);
        break;
    default:
        copy_str(out, cap, val ? "ON" : "OFF");
        break;
    }
}

static void format_game_detail(const rgds_menu_game_option_slot_t* slot, int32_t val, char* out, size_t cap) {
    if (slot->value_labels != NULL && val >= 0 && (size_t)val < slot->value_label_count) {
        copy_str(out, cap, slot->value_labels[val]);
        return;
    }
    if (slot->min_value == 0 && slot->max_value == 1) {
        copy_str(out, cap, val ? "ON" : "OFF");
        return;
    }
    snprintf(out, cap, "%d", val);
}

/* --------------------------------------------------------------------------
 * Initialization & Subsystem Integration (RGDS_SUBSYS_MENU)
 * -------------------------------------------------------------------------- */

rgds_status_t rgds_menu_init(rgds_menu_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->initialized = true;
    ctx->category = RGDS_MENU_CAT_GRAPHICS;
    ctx->capabilities = RGDS_CAP_ALL;
    rgds_menu_defaults(ctx, &ctx->live);
    ctx->draft = ctx->live;

    ctx->perf.paths.proc_stat = "/proc/stat";
    ctx->perf.paths.proc_meminfo = "/proc/meminfo";
    ctx->perf.paths.proc_self_status = "/proc/self/status";
    ctx->perf.paths.cpufreq_glob = "/sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq";
    ctx->perf.paths.thermal_glob = "/sys/class/thermal/thermal_zone*";
    ctx->perf.paths.devfreq_glob = "/sys/class/devfreq/*";
    ctx->perf.paths.fdinfo_glob = "/proc/self/fdinfo/*";

    return RGDS_OK;
}

void rgds_menu_shutdown(rgds_menu_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    ctx->open = false;
    ctx->initialized = false;
}

static rgds_status_t menu_vt_render_overlay(void* impl_ctx) {
    rgds_menu_ctx_t* ctx = (rgds_menu_ctx_t*)impl_ctx;
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    ctx->overlay_render_count++;
    return RGDS_OK;
}

static rgds_status_t menu_vt_handle_event(void* impl_ctx, uint32_t event_id) {
    rgds_menu_ctx_t* ctx = (rgds_menu_ctx_t*)impl_ctx;
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    const char* dir = (ctx->save_dir[0] != '\0') ? ctx->save_dir : NULL;
    switch ((rgds_menu_event_id_t)event_id) {
    case RGDS_MENU_EVT_OPEN:
        rgds_menu_open(ctx);
        return RGDS_OK;
    case RGDS_MENU_EVT_CLOSE:
        rgds_menu_close(ctx);
        return RGDS_OK;
    case RGDS_MENU_EVT_CAT_PREV:
        return rgds_menu_nav(ctx, -1, 0, 0, RGDS_MENU_ACT_NONE, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_CAT_NEXT:
        return rgds_menu_nav(ctx, 1, 0, 0, RGDS_MENU_ACT_NONE, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_ROW_PREV:
        return rgds_menu_nav(ctx, 0, -1, 0, RGDS_MENU_ACT_NONE, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_ROW_NEXT:
        return rgds_menu_nav(ctx, 0, 1, 0, RGDS_MENU_ACT_NONE, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_VAL_DEC:
        return rgds_menu_nav(ctx, 0, 0, -1, RGDS_MENU_ACT_NONE, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_VAL_INC:
        return rgds_menu_nav(ctx, 0, 0, 1, RGDS_MENU_ACT_NONE, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_APPLY:
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_APPLY, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_CANCEL:
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_CANCEL, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_DEFAULTS:
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_DEFAULTS, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_VANILLA:
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_VANILLA, dir, ctx->default_apply_fn, ctx->default_apply_ctx);
    case RGDS_MENU_EVT_TOGGLE_OVERLAY:
        rgds_perf_overlay_set_enabled(ctx, !rgds_perf_overlay_is_enabled(ctx));
        return RGDS_OK;
    default:
        return RGDS_ERR_INVALID_ARG;
    }
}

static const rgds_menu_vtable_t g_menu_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_menu_vtable_t),
    .render_overlay = menu_vt_render_overlay,
    .handle_event = menu_vt_handle_event
};

static rgds_status_t menu_subsys_init(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    rgds_menu_ctx_t* ctx = (rgds_menu_ctx_t*)impl_ctx;
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!ctx->initialized) {
        return rgds_menu_init(ctx);
    }
    return RGDS_OK;
}

static void menu_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    rgds_menu_shutdown((rgds_menu_ctx_t*)impl_ctx);
}

static rgds_status_t menu_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    rgds_menu_ctx_t* ctx = (rgds_menu_ctx_t*)impl_ctx;
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    ctx->open = false;
    return RGDS_OK;
}

static rgds_status_t menu_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    (void)impl_ctx;
    return RGDS_OK;
}

static rgds_subsystem_desc_t g_menu_subsys_desc = {
    .id = RGDS_SUBSYS_MENU,
    .name = "menu",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 0u,
    .deps = { RGDS_SUBSYS_CORE },
    .init = menu_subsys_init,
    .shutdown = menu_subsys_shutdown,
    .suspend = menu_subsys_suspend,
    .resume = menu_subsys_resume,
    .impl_ctx = NULL,
    .vtable = &g_menu_vtable
};

const rgds_subsystem_desc_t* rgds_menu_subsystem_descriptor(rgds_menu_ctx_t* menu_ctx) {
    g_menu_subsys_desc.impl_ctx = menu_ctx;
    return &g_menu_subsys_desc;
}

rgds_status_t rgds_menu_subsystem_register(
    rgds_runtime_ctx_t* runtime,
    rgds_menu_ctx_t* menu_ctx) {
    if (runtime == NULL || menu_ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    return rgds_runtime_register_subsystem(runtime, rgds_menu_subsystem_descriptor(menu_ctx));
}

/* --------------------------------------------------------------------------
 * Categories, Capabilities, Presets, & Per-Game Extension Registration
 * -------------------------------------------------------------------------- */

const char* rgds_menu_category_name(rgds_menu_category_t cat) {
    if (cat < 0 || cat >= RGDS_MENU_CAT_COUNT) {
        return "UNKNOWN";
    }
    return g_category_names[cat];
}

const char* rgds_menu_core_option_key(rgds_core_option_t opt) {
    if (opt < 0 || opt >= RGDS_OPT_CORE_COUNT) {
        return NULL;
    }
    return g_core_meta[opt].key;
}

const char* rgds_menu_core_option_label(rgds_core_option_t opt) {
    if (opt < 0 || opt >= RGDS_OPT_CORE_COUNT) {
        return NULL;
    }
    return g_core_meta[opt].label;
}

void rgds_menu_set_capabilities(rgds_menu_ctx_t* ctx, uint64_t caps) {
    if (ctx == NULL) {
        return;
    }
    ctx->capabilities = caps & RGDS_CAP_ALL;
}

uint64_t rgds_menu_get_capabilities(const rgds_menu_ctx_t* ctx) {
    return (ctx != NULL) ? ctx->capabilities : 0u;
}

rgds_status_t rgds_menu_register_core_hooks(
    rgds_menu_ctx_t* ctx,
    rgds_core_option_t opt,
    rgds_menu_option_validate_fn validate,
    rgds_menu_option_commit_fn commit,
    void* user_ctx) {
    if (ctx == NULL || !ctx->initialized || opt < 0 || opt >= RGDS_OPT_CORE_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (validate != NULL && !validate(ctx->live.core_values[opt], user_ctx)) {
        return RGDS_ERR_INVALID_ARG;
    }
    ctx->core_validators[opt] = validate;
    ctx->core_commits[opt] = commit;
    ctx->core_user_ctx[opt] = user_ctx;
    ctx->capabilities |= RGDS_CAP(opt);
    if (commit != NULL) {
        commit(ctx->live.core_values[opt], user_ctx);
    }
    return RGDS_OK;
}

rgds_status_t rgds_menu_register_game_option(
    rgds_menu_ctx_t* ctx,
    const rgds_menu_game_option_desc_t* desc,
    int32_t* out_option_id) {
    if (ctx == NULL || !ctx->initialized || desc == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (desc->key == NULL || desc->key[0] == '\0' || desc->label == NULL || desc->label[0] == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    if (desc->category < 0 || desc->category >= RGDS_MENU_CAT_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (desc->min_value > desc->max_value) {
        return RGDS_ERR_INVALID_ARG;
    }
    int32_t step = (desc->step > 0) ? desc->step : 1;
    if (desc->default_value < desc->min_value || desc->default_value > desc->max_value ||
        desc->vanilla_value < desc->min_value || desc->vanilla_value > desc->max_value) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (step > 1 && (((desc->default_value - desc->min_value) % step) != 0 ||
                     ((desc->vanilla_value - desc->min_value) % step) != 0)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (desc->validate != NULL && !desc->validate(desc->default_value, desc->user_ctx)) {
        return RGDS_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
        if (ctx->game_options[i].active && strcmp(ctx->game_options[i].key, desc->key) == 0) {
            return RGDS_ERR_ALREADY_INIT;
        }
    }
    if (ctx->game_option_count >= RGDS_MENU_MAX_GAME_OPTIONS) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    uint32_t idx = ctx->game_option_count++;
    rgds_menu_game_option_slot_t* slot = &ctx->game_options[idx];
    memset(slot, 0, sizeof(*slot));
    slot->active = true;
    copy_str(slot->key, sizeof(slot->key), desc->key);
    copy_str(slot->label, sizeof(slot->label), desc->label);
    copy_str(slot->help, sizeof(slot->help), desc->help ? desc->help : "");
    slot->category = desc->category;
    slot->min_value = desc->min_value;
    slot->max_value = desc->max_value;
    slot->step = step;
    slot->default_value = desc->default_value;
    slot->vanilla_value = desc->vanilla_value;
    slot->value_labels = desc->value_labels;
    slot->value_label_count = desc->value_label_count;
    slot->validate = desc->validate;
    slot->commit = desc->commit;
    slot->user_ctx = desc->user_ctx;

    ctx->live.game_values[idx] = desc->default_value;
    ctx->draft.game_values[idx] = desc->default_value;

    if (out_option_id != NULL) {
        *out_option_id = (int32_t)idx;
    }
    return RGDS_OK;
}

rgds_status_t rgds_menu_get_core_option(
    const rgds_menu_ctx_t* ctx,
    rgds_core_option_t opt,
    int32_t* out_value) {
    if (ctx == NULL || out_value == NULL || opt < 0 || opt >= RGDS_OPT_CORE_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_value = ctx->live.core_values[opt];
    return RGDS_OK;
}

rgds_status_t rgds_menu_set_core_option(
    rgds_menu_ctx_t* ctx,
    rgds_core_option_t opt,
    int32_t value) {
    if (ctx == NULL || !ctx->initialized || opt < 0 || opt >= RGDS_OPT_CORE_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!core_value_valid(opt, value)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->core_validators[opt] != NULL &&
        !ctx->core_validators[opt](value, ctx->core_user_ctx[opt])) {
        return RGDS_ERR_INVALID_ARG;
    }
    ctx->live.core_values[opt] = value;
    ctx->draft.core_values[opt] = value;
    if (opt == RGDS_OPT_PERF_OVERLAY) {
        rgds_perf_overlay_set_enabled(ctx, value != 0);
    }
    if (ctx->core_commits[opt] != NULL) {
        ctx->core_commits[opt](value, ctx->core_user_ctx[opt]);
    }
    return RGDS_OK;
}

rgds_status_t rgds_menu_get_game_option(
    const rgds_menu_ctx_t* ctx,
    int32_t option_id,
    int32_t* out_value) {
    if (ctx == NULL || out_value == NULL || option_id < 0 ||
        (uint32_t)option_id >= ctx->game_option_count) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_value = ctx->live.game_values[option_id];
    return RGDS_OK;
}

rgds_status_t rgds_menu_set_game_option(
    rgds_menu_ctx_t* ctx,
    int32_t option_id,
    int32_t value) {
    if (ctx == NULL || !ctx->initialized || option_id < 0 ||
        (uint32_t)option_id >= ctx->game_option_count) {
        return RGDS_ERR_INVALID_ARG;
    }
    const rgds_menu_game_option_slot_t* slot = &ctx->game_options[option_id];
    if (!game_value_valid(slot, value)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (slot->validate != NULL && !slot->validate(value, slot->user_ctx)) {
        return RGDS_ERR_INVALID_ARG;
    }
    ctx->live.game_values[option_id] = value;
    ctx->draft.game_values[option_id] = value;
    if (slot->commit != NULL) {
        slot->commit(value, slot->user_ctx);
    }
    return RGDS_OK;
}

void rgds_menu_defaults(const rgds_menu_ctx_t* ctx, rgds_menu_settings_t* out_settings) {
    if (out_settings == NULL) {
        return;
    }
    memset(out_settings, 0, sizeof(*out_settings));
    for (int i = 0; i < RGDS_OPT_CORE_COUNT; ++i) {
        out_settings->core_values[i] = g_core_meta[i].default_val;
    }
    if (ctx != NULL) {
        for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
            if (ctx->game_options[i].active) {
                out_settings->game_values[i] = ctx->game_options[i].default_value;
            }
        }
    }
}

void rgds_menu_vanilla(const rgds_menu_ctx_t* ctx, rgds_menu_settings_t* out_settings) {
    if (out_settings == NULL) {
        return;
    }
    memset(out_settings, 0, sizeof(*out_settings));
    for (int i = 0; i < RGDS_OPT_CORE_COUNT; ++i) {
        out_settings->core_values[i] = g_core_meta[i].vanilla_val;
    }
    if (ctx != NULL) {
        for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
            if (ctx->game_options[i].active) {
                out_settings->game_values[i] = ctx->game_options[i].vanilla_value;
            }
        }
    }
}

bool rgds_menu_resolution_size(int32_t preset, int32_t* out_w, int32_t* out_h) {
    if (preset < 0 || preset > 3 || out_w == NULL || out_h == NULL) {
        return false;
    }
    *out_w = g_res_widths[preset];
    *out_h = g_res_heights[preset];
    return true;
}

uint32_t rgds_menu_fps_preset(int32_t preset) {
    if (preset < 0 || preset > 2) {
        return 60u;
    }
    return g_fps_rates[preset];
}

/* --------------------------------------------------------------------------
 * Shared Visual Filters (Scanlines & Light CRT)
 * -------------------------------------------------------------------------- */

rgds_status_t rgds_menu_apply_visual_filter(
    uint8_t* rgba,
    int32_t width,
    int32_t height,
    rgds_visual_filter_mode_t mode,
    int32_t intensity_level) {
    if (rgba == NULL || width <= 0 || height <= 0 || intensity_level < 0 || intensity_level > 4) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (mode < RGDS_FILTER_NONE || mode > RGDS_FILTER_LIGHT_CRT) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (mode == RGDS_FILTER_NONE || intensity_level == 0) {
        return RGDS_OK;
    }

    /* Intensity 1..4 maps to 25%, 50%, 75%, 100% of filter strength */
    const uint32_t strength_256 = (uint32_t)intensity_level * 64u; /* max 256 */

    for (int32_t y = 0; y < height; ++y) {
        const bool odd_row = (y & 1) != 0;
        for (int32_t x = 0; x < width; ++x) {
            uint8_t* px = rgba + ((size_t)y * (size_t)width + (size_t)x) * 4u;
            uint32_t r = px[0];
            uint32_t g = px[1];
            uint32_t b = px[2];

            if (mode == RGDS_FILTER_SCANLINES) {
                if (odd_row) {
                    /* Darken odd scanlines up to ~45% at intensity 4 */
                    uint32_t dim = (115u * strength_256) >> 8;
                    uint32_t scale = 256u - dim;
                    r = (r * scale) >> 8;
                    g = (g * scale) >> 8;
                    b = (b * scale) >> 8;
                }
            } else if (mode == RGDS_FILTER_LIGHT_CRT) {
                /* Mild scanline attenuation + subtle RGB phosphor triad mask */
                if (odd_row) {
                    uint32_t dim = (80u * strength_256) >> 8;
                    uint32_t scale = 256u - dim;
                    r = (r * scale) >> 8;
                    g = (g * scale) >> 8;
                    b = (b * scale) >> 8;
                }
                uint32_t mask_att = (36u * strength_256) >> 8;
                uint32_t keep = 256u - mask_att;
                int32_t sub = x % 3;
                if (sub == 0) {
                    g = (g * keep) >> 8;
                    b = (b * keep) >> 8;
                } else if (sub == 1) {
                    r = (r * keep) >> 8;
                    b = (b * keep) >> 8;
                } else {
                    r = (r * keep) >> 8;
                    g = (g * keep) >> 8;
                }
            }

            px[0] = (uint8_t)(r > 255u ? 255u : r);
            px[1] = (uint8_t)(g > 255u ? 255u : g);
            px[2] = (uint8_t)(b > 255u ? 255u : b);
        }
    }
    return RGDS_OK;
}

/* --------------------------------------------------------------------------
 * Navigation, Validation & Atomic Persistence via rgds_save
 * -------------------------------------------------------------------------- */

void rgds_menu_open(rgds_menu_ctx_t* ctx) {
    if (ctx == NULL || !ctx->initialized) {
        return;
    }
    ctx->open = true;
    ctx->dirty = false;
    ctx->last_error = RGDS_MENU_ERR_NONE;
    ctx->selected_row = 0u;
    ctx->scroll_offset = 0u;
    ctx->draft = ctx->live;
}

void rgds_menu_close(rgds_menu_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    ctx->open = false;
}

bool rgds_menu_is_open(const rgds_menu_ctx_t* ctx) {
    return (ctx != NULL) && ctx->open;
}

size_t rgds_menu_get_rows(
    const rgds_menu_ctx_t* ctx,
    rgds_menu_row_t* out_rows,
    size_t max_rows) {
    if (ctx == NULL || !ctx->initialized || out_rows == NULL || max_rows == 0u) {
        return 0u;
    }
    size_t count = 0u;

    for (int i = 0; i < RGDS_OPT_CORE_COUNT && count < max_rows; ++i) {
        const core_opt_meta_t* m = &g_core_meta[i];
        if (m->category != ctx->category) {
            continue;
        }
        if ((ctx->capabilities & RGDS_CAP(i)) == 0u) {
            continue;
        }
        rgds_menu_row_t* r = &out_rows[count];
        memset(r, 0, sizeof(*r));
        r->x = 12;
        r->y = 48 + (int32_t)count * 31;
        r->w = 296;
        r->h = 28;
        r->is_game_option = false;
        r->option_id = i;
        r->value = ctx->draft.core_values[i];
        copy_str(r->label, sizeof(r->label), m->label);
        format_core_detail((rgds_core_option_t)i, r->value, r->detail, sizeof(r->detail));
        copy_str(r->help, sizeof(r->help), m->help);
        count++;
    }

    for (uint32_t i = 0u; i < ctx->game_option_count && count < max_rows; ++i) {
        const rgds_menu_game_option_slot_t* slot = &ctx->game_options[i];
        if (!slot->active || slot->category != ctx->category) {
            continue;
        }
        rgds_menu_row_t* r = &out_rows[count];
        memset(r, 0, sizeof(*r));
        r->x = 12;
        r->y = 48 + (int32_t)count * 31;
        r->w = 296;
        r->h = 28;
        r->is_game_option = true;
        r->option_id = (int32_t)i;
        r->value = ctx->draft.game_values[i];
        copy_str(r->label, sizeof(r->label), slot->label);
        format_game_detail(slot, r->value, r->detail, sizeof(r->detail));
        copy_str(r->help, sizeof(r->help), slot->help);
        count++;
    }

    return count;
}

bool rgds_menu_validate_candidate(
    const rgds_menu_ctx_t* ctx,
    const rgds_menu_settings_t* candidate) {
    if (ctx == NULL || !ctx->initialized || candidate == NULL) {
        return false;
    }

    for (int i = 0; i < RGDS_OPT_CORE_COUNT; ++i) {
        int32_t v = candidate->core_values[i];
        if (!core_value_valid((rgds_core_option_t)i, v)) {
            return false;
        }
        if (v != ctx->live.core_values[i]) {
            if ((ctx->capabilities & RGDS_CAP(i)) == 0u) {
                return false;
            }
            if (ctx->core_validators[i] != NULL &&
                !ctx->core_validators[i](v, ctx->core_user_ctx[i])) {
                return false;
            }
        }
    }

    for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
        const rgds_menu_game_option_slot_t* slot = &ctx->game_options[i];
        if (!slot->active) {
            continue;
        }
        int32_t v = candidate->game_values[i];
        if (!game_value_valid(slot, v)) {
            return false;
        }
        if (v != ctx->live.game_values[i] && slot->validate != NULL) {
            if (!slot->validate(v, slot->user_ctx)) {
                return false;
            }
        }
    }

    return true;
}

/* Binary serialization format for rgds_save_config_write / read:
 * Header: magic (u32), version (u32), core_count (u32), game_count (u32)
 * Core values: int32_t[core_count]
 * Game entries: each entry = key[RGDS_MENU_KEY_MAX] + int32_t value
 */
typedef struct serialized_config_hdr_s {
    uint32_t magic;
    uint32_t version;
    uint32_t core_count;
    uint32_t game_count;
} serialized_config_hdr_t;

typedef struct serialized_game_entry_s {
    char key[RGDS_MENU_KEY_MAX];
    int32_t value;
} serialized_game_entry_t;

rgds_status_t rgds_menu_save(const rgds_menu_ctx_t* ctx, const char* save_dir) {
    if (ctx == NULL || !ctx->initialized || save_dir == NULL || *save_dir == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }

    uint8_t blob[sizeof(serialized_config_hdr_t) +
                 RGDS_OPT_CORE_COUNT * sizeof(int32_t) +
                 RGDS_MENU_MAX_GAME_OPTIONS * sizeof(serialized_game_entry_t)];
    size_t offset = 0u;

    serialized_config_hdr_t hdr = {
        .magic = RGDS_MENU_CONFIG_MAGIC,
        .version = RGDS_MENU_CONFIG_VERSION,
        .core_count = RGDS_OPT_CORE_COUNT,
        .game_count = ctx->game_option_count
    };
    memcpy(blob + offset, &hdr, sizeof(hdr));
    offset += sizeof(hdr);

    memcpy(blob + offset, ctx->live.core_values, sizeof(ctx->live.core_values));
    offset += sizeof(ctx->live.core_values);

    for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
        serialized_game_entry_t ent;
        memset(&ent, 0, sizeof(ent));
        copy_str(ent.key, sizeof(ent.key), ctx->game_options[i].key);
        ent.value = ctx->live.game_values[i];
        memcpy(blob + offset, &ent, sizeof(ent));
        offset += sizeof(ent);
    }

    return rgds_save_config_write(save_dir, blob, offset);
}

rgds_status_t rgds_menu_load(
    rgds_menu_ctx_t* ctx,
    const char* save_dir,
    bool* out_recovered_from_bak) {
    if (ctx == NULL || !ctx->initialized || save_dir == NULL || *save_dir == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }

    uint8_t blob[sizeof(serialized_config_hdr_t) +
                 RGDS_OPT_CORE_COUNT * sizeof(int32_t) +
                 RGDS_MENU_MAX_GAME_OPTIONS * sizeof(serialized_game_entry_t)];
    size_t got_len = 0u;
    rgds_status_t st = rgds_save_config_read(
        save_dir, blob, sizeof(blob), &got_len, out_recovered_from_bak);
    if (st != RGDS_OK) {
        return st;
    }
    if (got_len < sizeof(serialized_config_hdr_t)) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    serialized_config_hdr_t hdr;
    memcpy(&hdr, blob, sizeof(hdr));
    if (hdr.magic != RGDS_MENU_CONFIG_MAGIC || hdr.version != RGDS_MENU_CONFIG_VERSION ||
        hdr.core_count != RGDS_OPT_CORE_COUNT || hdr.game_count > RGDS_MENU_MAX_GAME_OPTIONS) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    size_t expected_len = sizeof(hdr) +
                          (size_t)hdr.core_count * sizeof(int32_t) +
                          (size_t)hdr.game_count * sizeof(serialized_game_entry_t);
    if (got_len != expected_len) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    rgds_menu_settings_t candidate;
    rgds_menu_defaults(ctx, &candidate);

    size_t offset = sizeof(hdr);
    int32_t loaded_core[RGDS_OPT_CORE_COUNT];
    memcpy(loaded_core, blob + offset, sizeof(loaded_core));
    offset += sizeof(loaded_core);

    for (int i = 0; i < RGDS_OPT_CORE_COUNT; ++i) {
        if (core_value_valid((rgds_core_option_t)i, loaded_core[i])) {
            candidate.core_values[i] = loaded_core[i];
        }
    }

    for (uint32_t g = 0u; g < hdr.game_count; ++g) {
        serialized_game_entry_t ent;
        memcpy(&ent, blob + offset, sizeof(ent));
        offset += sizeof(ent);
        ent.key[RGDS_MENU_KEY_MAX - 1u] = '\0';
        for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
            if (ctx->game_options[i].active &&
                strcmp(ctx->game_options[i].key, ent.key) == 0 &&
                game_value_valid(&ctx->game_options[i], ent.value)) {
                candidate.game_values[i] = ent.value;
                break;
            }
        }
    }

    ctx->live = candidate;
    ctx->draft = candidate;
    ctx->dirty = false;
    ctx->last_error = RGDS_MENU_ERR_NONE;
    rgds_perf_overlay_set_enabled(ctx, ctx->live.core_values[RGDS_OPT_PERF_OVERLAY] != 0);
    return RGDS_OK;
}

rgds_status_t rgds_menu_apply_and_save(
    rgds_menu_ctx_t* ctx,
    const char* save_dir,
    rgds_menu_apply_fn apply_fn,
    void* apply_ctx) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (!rgds_menu_validate_candidate(ctx, &ctx->draft)) {
        ctx->last_error = RGDS_MENU_ERR_INVALID_CANDIDATE;
        return RGDS_ERR_INVALID_ARG;
    }

    if (apply_fn != NULL && !apply_fn(&ctx->draft, apply_ctx)) {
        ctx->last_error = RGDS_MENU_ERR_INVALID_CANDIDATE;
        return RGDS_ERR_BAD_STATE;
    }

    /* Persist before mutating live state so a save failure leaves live intact */
    rgds_menu_ctx_t temp_ctx = *ctx;
    temp_ctx.live = ctx->draft;
    if (save_dir != NULL && *save_dir != '\0') {
        rgds_status_t st = rgds_menu_save(&temp_ctx, save_dir);
        if (st != RGDS_OK) {
            ctx->last_error = RGDS_MENU_ERR_SAVE_FAILED;
            return st;
        }
    }

    rgds_menu_settings_t prev = ctx->live;
    ctx->live = ctx->draft;
    ctx->dirty = false;
    ctx->last_error = RGDS_MENU_ERR_NONE;
    ctx->open = false;

    for (int i = 0; i < RGDS_OPT_CORE_COUNT; ++i) {
        if (prev.core_values[i] != ctx->live.core_values[i]) {
            if (i == RGDS_OPT_PERF_OVERLAY) {
                rgds_perf_overlay_set_enabled(ctx, ctx->live.core_values[i] != 0);
            }
            if (ctx->core_commits[i] != NULL) {
                ctx->core_commits[i](ctx->live.core_values[i], ctx->core_user_ctx[i]);
            }
        }
    }
    for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
        if (ctx->game_options[i].active &&
            prev.game_values[i] != ctx->live.game_values[i] &&
            ctx->game_options[i].commit != NULL) {
            ctx->game_options[i].commit(ctx->live.game_values[i], ctx->game_options[i].user_ctx);
        }
    }

    return RGDS_OK;
}

static void apply_capability_preset(rgds_menu_ctx_t* ctx, bool vanilla) {
    rgds_menu_settings_t preset;
    if (vanilla) {
        rgds_menu_vanilla(ctx, &preset);
    } else {
        rgds_menu_defaults(ctx, &preset);
    }
    for (int i = 0; i < RGDS_OPT_CORE_COUNT; ++i) {
        if ((ctx->capabilities & RGDS_CAP(i)) != 0u) {
            ctx->draft.core_values[i] = preset.core_values[i];
        }
    }
    for (uint32_t i = 0u; i < ctx->game_option_count; ++i) {
        if (ctx->game_options[i].active) {
            ctx->draft.game_values[i] = preset.game_values[i];
        }
    }
    ctx->dirty = memcmp(&ctx->live, &ctx->draft, sizeof(ctx->live)) != 0;
    ctx->last_error = RGDS_MENU_ERR_NONE;
}

static void step_row_value(rgds_menu_ctx_t* ctx, const rgds_menu_row_t* row, int32_t dir) {
    if (row->is_game_option) {
        uint32_t idx = (uint32_t)row->option_id;
        const rgds_menu_game_option_slot_t* slot = &ctx->game_options[idx];
        ctx->draft.game_values[idx] = step_range(
            ctx->draft.game_values[idx], slot->min_value, slot->max_value, slot->step, dir);
    } else {
        int32_t opt = row->option_id;
        const core_opt_meta_t* m = &g_core_meta[opt];
        ctx->draft.core_values[opt] = step_range(
            ctx->draft.core_values[opt], m->min_val, m->max_val, m->step, dir);
    }
    ctx->dirty = memcmp(&ctx->live, &ctx->draft, sizeof(ctx->live)) != 0;
    ctx->last_error = RGDS_MENU_ERR_NONE;
}

rgds_status_t rgds_menu_nav(
    rgds_menu_ctx_t* ctx,
    int32_t cat_delta,
    int32_t row_delta,
    int32_t val_delta,
    rgds_menu_action_t action,
    const char* save_dir,
    rgds_menu_apply_fn apply_fn,
    void* apply_ctx) {
    if (ctx == NULL || !ctx->initialized || !ctx->open) {
        return RGDS_ERR_BAD_STATE;
    }

    if (action == RGDS_MENU_ACT_CANCEL) {
        ctx->draft = ctx->live;
        ctx->dirty = false;
        ctx->last_error = RGDS_MENU_ERR_NONE;
        ctx->open = false;
        return RGDS_OK;
    }
    if (action == RGDS_MENU_ACT_DEFAULTS) {
        apply_capability_preset(ctx, false);
        return RGDS_OK;
    }
    if (action == RGDS_MENU_ACT_VANILLA) {
        apply_capability_preset(ctx, true);
        return RGDS_OK;
    }
    if (action == RGDS_MENU_ACT_APPLY) {
        return rgds_menu_apply_and_save(ctx, save_dir, apply_fn, apply_ctx);
    }

    if (cat_delta != 0) {
        int32_t c = (int32_t)ctx->category + (cat_delta > 0 ? 1 : (RGDS_MENU_CAT_COUNT - 1));
        ctx->category = (rgds_menu_category_t)(c % RGDS_MENU_CAT_COUNT);
        ctx->selected_row = 0u;
        ctx->scroll_offset = 0u;
        return RGDS_OK;
    }

    rgds_menu_row_t rows[RGDS_MENU_MAX_TOTAL_ROWS];
    size_t n = rgds_menu_get_rows(ctx, rows, RGDS_MENU_MAX_TOTAL_ROWS);
    if (n == 0u) {
        return RGDS_OK;
    }

    if (row_delta != 0) {
        uint32_t delta = (row_delta > 0) ? 1u : (uint32_t)(n - 1u);
        ctx->selected_row = (ctx->selected_row + delta) % (uint32_t)n;
        if (ctx->selected_row < ctx->scroll_offset) {
            ctx->scroll_offset = ctx->selected_row;
        }
        if (ctx->selected_row >= ctx->scroll_offset + RGDS_MENU_VISIBLE_ROWS) {
            ctx->scroll_offset = ctx->selected_row - (RGDS_MENU_VISIBLE_ROWS - 1u);
        }
        return RGDS_OK;
    }

    if (val_delta != 0 && ctx->selected_row < n) {
        step_row_value(ctx, &rows[ctx->selected_row], val_delta);
    }
    return RGDS_OK;
}

static bool hit_rect(int32_t x, int32_t y, int32_t rx, int32_t ry, int32_t rw, int32_t rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

rgds_status_t rgds_menu_tap(
    rgds_menu_ctx_t* ctx,
    int32_t x,
    int32_t y,
    const char* save_dir,
    rgds_menu_apply_fn apply_fn,
    void* apply_ctx) {
    if (ctx == NULL || !ctx->initialized || !ctx->open) {
        return RGDS_ERR_BAD_STATE;
    }
    if (!hit_rect(x, y, 0, 0, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT)) {
        return RGDS_ERR_INVALID_ARG;
    }

    /* 8 category tabs in 2 rows x 4 columns */
    for (int i = 0; i < RGDS_MENU_CAT_COUNT; ++i) {
        int32_t col = i % 4;
        int32_t row = i / 4;
        if (hit_rect(x, y, 4 + col * 79, 6 + row * 17, 76, 15)) {
            ctx->category = (rgds_menu_category_t)i;
            ctx->selected_row = 0u;
            ctx->scroll_offset = 0u;
            return RGDS_OK;
        }
    }

    /* Footer action buttons */
    if (hit_rect(x, y, 6, 204, 72, 30)) {
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_CANCEL, save_dir, apply_fn, apply_ctx);
    }
    if (hit_rect(x, y, 82, 204, 78, 30)) {
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_DEFAULTS, save_dir, apply_fn, apply_ctx);
    }
    if (hit_rect(x, y, 164, 204, 74, 30)) {
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_VANILLA, save_dir, apply_fn, apply_ctx);
    }
    if (hit_rect(x, y, 242, 204, 72, 30)) {
        return rgds_menu_nav(ctx, 0, 0, 0, RGDS_MENU_ACT_APPLY, save_dir, apply_fn, apply_ctx);
    }

    /* Visible option rows */
    rgds_menu_row_t rows[RGDS_MENU_MAX_TOTAL_ROWS];
    size_t n = rgds_menu_get_rows(ctx, rows, RGDS_MENU_MAX_TOTAL_ROWS);
    for (size_t vis = 0u; vis < RGDS_MENU_VISIBLE_ROWS && ctx->scroll_offset + vis < n; ++vis) {
        int32_t ry = 48 + (int32_t)vis * 31;
        if (hit_rect(x, y, 12, ry, 296, 28)) {
            size_t idx = ctx->scroll_offset + vis;
            ctx->selected_row = (uint32_t)idx;
            if (x >= 210) {
                step_row_value(ctx, &rows[idx], (x < 258) ? -1 : 1);
            }
            break;
        }
    }

    return RGDS_OK;
}

/* --------------------------------------------------------------------------
 * Compact 5x7 Bitmap Font & 320x240 Software Menu / Overlay Renderer
 * -------------------------------------------------------------------------- */

static const char g_font_chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-./%:=+?";
static const uint8_t g_font_glyphs[][7] = {
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14},
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
    {0,0,0,31,0,0,0},{0,0,0,0,0,12,12},{1,2,2,4,8,8,16},
    {25,25,2,4,8,19,19},{0,12,12,0,12,12,0},{0,0,31,0,31,0,0},
    {0,4,4,31,4,4,0},{14,17,1,2,4,0,4}
};

static void draw_rect_rgba(
    uint8_t* rgba,
    int32_t width,
    int32_t height,
    int32_t x,
    int32_t y,
    int32_t w,
    int32_t h,
    uint32_t rgb,
    uint8_t alpha) {
    uint8_t r = (uint8_t)((rgb >> 16) & 0xFFu);
    uint8_t g = (uint8_t)((rgb >> 8) & 0xFFu);
    uint8_t b = (uint8_t)(rgb & 0xFFu);
    for (int32_t j = y; j < y + h; ++j) {
        if (j < 0 || j >= height) {
            continue;
        }
        for (int32_t i = x; i < x + w; ++i) {
            if (i < 0 || i >= width) {
                continue;
            }
            uint8_t* px = rgba + ((size_t)j * (size_t)width + (size_t)i) * 4u;
            px[0] = (uint8_t)((r * alpha + px[0] * (255u - alpha)) / 255u);
            px[1] = (uint8_t)((g * alpha + px[1] * (255u - alpha)) / 255u);
            px[2] = (uint8_t)((b * alpha + px[2] * (255u - alpha)) / 255u);
            px[3] = 255u;
        }
    }
}

static void draw_text_rgba(
    uint8_t* rgba,
    int32_t width,
    int32_t height,
    int32_t x,
    int32_t y,
    const char* s,
    uint32_t rgb) {
    if (s == NULL) {
        return;
    }
    uint8_t r = (uint8_t)((rgb >> 16) & 0xFFu);
    uint8_t g = (uint8_t)((rgb >> 8) & 0xFFu);
    uint8_t b = (uint8_t)(rgb & 0xFFu);

    for (; *s != '\0' && x + 5 <= width; ++s, x += 6) {
        unsigned char ch = (unsigned char)toupper((unsigned char)*s);
        if (ch == ' ') {
            continue;
        }
        const char* found = strchr(g_font_chars, (int)ch);
        if (found == NULL) {
            if (ch == '<' || ch == '>') {
                for (int j = 0; j < 7; ++j) {
                    int px_i = (ch == '<') ? abs(j - 3) : (4 - abs(j - 3));
                    int32_t xx = x + px_i;
                    int32_t yy = y + j;
                    if (xx >= 0 && xx < width && yy >= 0 && yy < height) {
                        uint8_t* px = rgba + ((size_t)yy * (size_t)width + (size_t)xx) * 4u;
                        px[0] = r; px[1] = g; px[2] = b; px[3] = 255u;
                    }
                }
            }
            continue;
        }
        const uint8_t* bits = g_font_glyphs[found - g_font_chars];
        for (int j = 0; j < 7; ++j) {
            int32_t yy = y + j;
            if (yy < 0 || yy >= height) {
                continue;
            }
            for (int i = 0; i < 5; ++i) {
                int32_t xx = x + i;
                if (xx < 0 || xx >= width) {
                    continue;
                }
                if ((bits[j] & (16u >> i)) != 0u) {
                    uint8_t* px = rgba + ((size_t)yy * (size_t)width + (size_t)xx) * 4u;
                    px[0] = r; px[1] = g; px[2] = b; px[3] = 255u;
                }
            }
        }
    }
}

rgds_status_t rgds_menu_draw(
    const rgds_menu_ctx_t* ctx,
    uint8_t* rgba_320x240,
    size_t buf_bytes) {
    if (ctx == NULL || !ctx->initialized || rgba_320x240 == NULL ||
        buf_bytes < (size_t)RGDS_MENU_WIDTH * (size_t)RGDS_MENU_HEIGHT * 4u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!ctx->open) {
        return RGDS_OK;
    }

    draw_rect_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                   0, 0, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT, 0x142018u, 220u);

    for (int i = 0; i < RGDS_MENU_CAT_COUNT; ++i) {
        int32_t col = i % 4;
        int32_t row = i / 4;
        int32_t tx = 4 + col * 79;
        int32_t ty = 6 + row * 17;
        bool active = (i == (int)ctx->category);
        draw_rect_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       tx, ty, 76, 15, active ? 0x8C7136u : 0x23352Bu, 230u);
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       tx + 4, ty + 4, g_category_names[i], active ? 0xFFF0BDu : 0xB5C1B4u);
    }

    rgds_menu_row_t rows[RGDS_MENU_MAX_TOTAL_ROWS];
    size_t n = rgds_menu_get_rows(ctx, rows, RGDS_MENU_MAX_TOTAL_ROWS);
    draw_rect_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                   8, 44, 304, 101, 0x10301Cu, 210u);

    if (n == 0u) {
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       18, 66, "NO OPTIONS IN CATEGORY", 0xC6D0D3u);
    } else {
        for (size_t vis = 0u; vis < RGDS_MENU_VISIBLE_ROWS && ctx->scroll_offset + vis < n; ++vis) {
            size_t idx = ctx->scroll_offset + vis;
            const rgds_menu_row_t* r = &rows[idx];
            int32_t ry = 48 + (int32_t)vis * 31;
            bool sel = (idx == ctx->selected_row);
            if (sel) {
                draw_rect_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                               r->x, ry, r->w, r->h, 0x284A32u, 230u);
            }
            draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                           20, ry + 10, r->label, sel ? 0xFFEDB0u : 0xE2E6D7u);
            draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                           225, ry + 10, r->detail, 0xF4DF9Bu);
        }
    }

    draw_rect_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                   12, 151, 296, 43, 0x273B2Du, 210u);
    if (n > 0u && ctx->selected_row < n) {
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       18, 158, rows[ctx->selected_row].help, 0xE8E6D5u);
    }
    if (ctx->last_error == RGDS_MENU_ERR_INVALID_CANDIDATE) {
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       18, 180, "INVALID SETTINGS REJECTED", 0xFFB289u);
    } else if (ctx->last_error == RGDS_MENU_ERR_SAVE_FAILED) {
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       18, 180, "SAVE FAILED - LIVE UNCHANGED", 0xFFB289u);
    } else if (ctx->dirty) {
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       18, 180, "UNSAVED CHANGES", 0xF0D98Cu);
    }

    static const char* const btn_labels[4] = { "CANCEL", "DEFAULTS", "VANILLA", "APPLY" };
    static const int32_t bx[4] = { 6, 82, 164, 242 };
    static const int32_t bw[4] = { 72, 78, 74, 72 };
    for (int i = 0; i < 4; ++i) {
        draw_rect_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       bx[i], 204, bw[i], 30, (i == 3) ? 0x8C7136u : 0x23352Bu, 235u);
        draw_text_rgba(rgba_320x240, RGDS_MENU_WIDTH, RGDS_MENU_HEIGHT,
                       bx[i] + 8, 215, btn_labels[i], 0xFFF0BDu);
    }

    return RGDS_OK;
}

/* --------------------------------------------------------------------------
 * 1 Hz Performance Overlay Telemetry Sampling (Honest GPU Utilization)
 * -------------------------------------------------------------------------- */

static bool read_line_file(const char* path, char* buf, size_t cap) {
    if (path == NULL || buf == NULL || cap == 0u) {
        return false;
    }
    FILE* f = fopen(path, "r");
    if (f == NULL) {
        return false;
    }
    bool ok = (fgets(buf, (int)cap, f) != NULL) && !ferror(f);
    if (ok && strchr(buf, '\n') == NULL && !feof(f)) {
        ok = false;
    }
    fclose(f);
    if (ok) {
        buf[strcspn(buf, "\r\n")] = '\0';
    }
    return ok;
}

static bool parse_u64_strict(const char* s, uint64_t* out) {
    if (s == NULL || out == NULL) {
        return false;
    }
    while (isspace((unsigned char)*s)) {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return false;
    }
    errno = 0;
    char* end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || end == s) {
        return false;
    }
    while (isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    *out = (uint64_t)v;
    return true;
}

static bool read_u64_file(const char* path, uint64_t* out) {
    char line[128];
    return read_line_file(path, line, sizeof(line)) && parse_u64_strict(line, out);
}

static bool path_join_2(char* out, size_t cap, const char* base, const char* tail) {
    int n = snprintf(out, cap, "%s/%s", base, tail);
    return n > 0 && (size_t)n < cap;
}

static rgds_perf_cpu_raw_t parse_cpu_stat_line(const char* line, const char* prefix) {
    rgds_perf_cpu_raw_t c;
    memset(&c, 0, sizeof(c));
    size_t plen = strlen(prefix);
    if (strncmp(line, prefix, plen) != 0) {
        return c;
    }
    const char* s = line + plen;
    for (unsigned i = 0u; i < 8u; ++i) {
        while (isspace((unsigned char)*s)) {
            s++;
        }
        if (!isdigit((unsigned char)*s)) {
            return c;
        }
        errno = 0;
        char* end = NULL;
        unsigned long long v = strtoull(s, &end, 10);
        if (errno != 0 || end == s || (*end != '\0' && !isspace((unsigned char)*end))) {
            return c;
        }
        c.ticks[i] = (uint64_t)v;
        s = end;
    }
    c.valid = true;
    return c;
}

static void sample_proc_stat(
    const char* path,
    rgds_perf_cpu_raw_t* out_total,
    rgds_perf_cpu_raw_t out_cores[RGDS_PERF_OVERLAY_MAX_CORES],
    uint32_t* out_core_count) {
    memset(out_total, 0, sizeof(*out_total));
    memset(out_cores, 0, sizeof(rgds_perf_cpu_raw_t) * RGDS_PERF_OVERLAY_MAX_CORES);
    *out_core_count = 0u;

    FILE* f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    char line[512];
    while (fgets(line, sizeof(line), f) != NULL) {
        if (strncmp(line, "cpu ", 4) == 0) {
            *out_total = parse_cpu_stat_line(line, "cpu ");
        } else if (strncmp(line, "cpu", 3) == 0 && isdigit((unsigned char)line[3])) {
            unsigned long idx = strtoul(line + 3, NULL, 10);
            if (idx < RGDS_PERF_OVERLAY_MAX_CORES) {
                char pfx[16];
                snprintf(pfx, sizeof(pfx), "cpu%lu ", idx);
                rgds_perf_cpu_raw_t core = parse_cpu_stat_line(line, pfx);
                if (core.valid) {
                    out_cores[idx] = core;
                    if ((uint32_t)(idx + 1u) > *out_core_count) {
                        *out_core_count = (uint32_t)(idx + 1u);
                    }
                }
            }
        }
    }
    fclose(f);
}

static bool compute_cpu_pct(const rgds_perf_cpu_raw_t* a, const rgds_perf_cpu_raw_t* b, double* out_pct) {
    if (!a->valid || !b->valid) {
        return false;
    }
    double total = 0.0;
    double busy = 0.0;
    for (unsigned i = 0u; i < 8u; ++i) {
        if (b->ticks[i] < a->ticks[i]) {
            return false;
        }
        double d = (double)(b->ticks[i] - a->ticks[i]);
        total += d;
        if (i != 3u && i != 4u && i != 7u) {
            busy += d;
        }
    }
    if (total <= 0.0) {
        return false;
    }
    *out_pct = (100.0 * busy) / total;
    return true;
}

static bool parse_kb_field(const char* line, const char* key, uint64_t* out_kb) {
    size_t klen = strlen(key);
    if (strncmp(line, key, klen) != 0) {
        return false;
    }
    const char* s = line + klen;
    while (isspace((unsigned char)*s)) {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return false;
    }
    errno = 0;
    char* end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || end == s) {
        return false;
    }
    *out_kb = (uint64_t)v;
    return true;
}

static void sample_memory(
    const rgds_perf_sysfs_paths_t* paths,
    rgds_perf_snapshot_t* snap) {
    char line[256];
    uint64_t total_kb = 0u, avail_kb = 0u, rss_kb = 0u;
    bool have_total = false, have_avail = false, have_rss = false;

    FILE* f = fopen(paths->proc_meminfo, "r");
    if (f != NULL) {
        while (fgets(line, sizeof(line), f) != NULL) {
            if (parse_kb_field(line, "MemTotal:", &total_kb)) {
                have_total = true;
            } else if (parse_kb_field(line, "MemAvailable:", &avail_kb)) {
                have_avail = true;
            }
            if (have_total && have_avail) {
                break;
            }
        }
        fclose(f);
    }

    f = fopen(paths->proc_self_status, "r");
    if (f != NULL) {
        while (fgets(line, sizeof(line), f) != NULL) {
            if (parse_kb_field(line, "VmRSS:", &rss_kb)) {
                have_rss = true;
                break;
            }
        }
        fclose(f);
    }

    if (have_total && total_kb > 0u && have_avail && avail_kb <= total_kb) {
        snap->ram_available = true;
        snap->ram_total_mib = (double)total_kb / 1024.0;
        snap->ram_used_mib = (double)(total_kb - avail_kb) / 1024.0;
    }
    if (have_rss) {
        snap->process_rss_mib = (double)rss_kb / 1024.0;
    }
}

static void sample_cpu_freqs(const char* cpufreq_glob, rgds_perf_snapshot_t* snap) {
    if (cpufreq_glob == NULL) {
        return;
    }
    glob_t g;
    memset(&g, 0, sizeof(g));
    if (glob(cpufreq_glob, 0, NULL, &g) != 0) {
        globfree(&g);
        return;
    }
    for (size_t i = 0u; i < g.gl_pathc && snap->cpu_freq_count < RGDS_PERF_OVERLAY_MAX_CORES; ++i) {
        uint64_t khz = 0u;
        if (read_u64_file(g.gl_pathv[i], &khz) && khz > 0u) {
            snap->cpu_freq_khz[snap->cpu_freq_count++] = khz;
        }
    }
    globfree(&g);
}

static void sample_thermals(const char* thermal_glob, rgds_perf_snapshot_t* snap) {
    if (thermal_glob == NULL) {
        return;
    }
    glob_t g;
    memset(&g, 0, sizeof(g));
    if (glob(thermal_glob, 0, NULL, &g) != 0) {
        globfree(&g);
        return;
    }
    for (size_t i = 0u; i < g.gl_pathc; ++i) {
        char type_path[512], temp_path[512], type_str[64], temp_str[64];
        if (!path_join_2(type_path, sizeof(type_path), g.gl_pathv[i], "type") ||
            !path_join_2(temp_path, sizeof(temp_path), g.gl_pathv[i], "temp")) {
            continue;
        }
        if (!read_line_file(type_path, type_str, sizeof(type_str)) ||
            !read_line_file(temp_path, temp_str, sizeof(temp_str))) {
            continue;
        }
        errno = 0;
        char* end = NULL;
        long mc = strtol(temp_str, &end, 10);
        if (errno != 0 || end == temp_str || *end != '\0' || mc < -40000L || mc > 150000L) {
            continue;
        }
        double c = (double)mc / 1000.0;
        if (!snap->cpu_temp_available &&
            (strcmp(type_str, "cpu-thermal") == 0 ||
             strcmp(type_str, "soc-thermal") == 0 ||
             strcmp(type_str, "x86_pkg_temp") == 0)) {
            snap->cpu_temp_available = true;
            snap->cpu_temp_c = c;
        } else if (!snap->gpu_temp_available && strcmp(type_str, "gpu-thermal") == 0) {
            snap->gpu_temp_available = true;
            snap->gpu_temp_c = c;
        }
    }
    globfree(&g);
}

static bool is_panfrost_devfreq_dir(const char* dir) {
    char drv_link[512], target[512];
    if (path_join_2(drv_link, sizeof(drv_link), dir, "device/driver")) {
        ssize_t n = readlink(drv_link, target, sizeof(target) - 1u);
        if (n > 0 && (size_t)n < sizeof(target)) {
            target[n] = '\0';
            const char* base = strrchr(target, '/');
            if (strcmp(base ? base + 1 : target, "panfrost") == 0) {
                return true;
            }
        }
    }
    /* Also allow mock/sysfs test directories that explicitly declare name=panfrost */
    char name_path[512], name_str[64];
    if (path_join_2(name_path, sizeof(name_path), dir, "name") &&
        read_line_file(name_path, name_str, sizeof(name_str))) {
        if (strstr(name_str, "panfrost") != NULL) {
            return true;
        }
    }
    return false;
}

static void sample_panfrost_gpu(const char* devfreq_glob, rgds_perf_snapshot_t* snap) {
    /* Strict separation: gpu_freq_hz is NEVER reported as gpu_util_pct.
     * gpu_util_available remains false ("N/A") unless a real GPU_ACTIVE or
     * Panfrost devfreq/sysfs busy counter is present. */
    snap->gpu_freq_available = false;
    snap->gpu_freq_hz = 0u;
    snap->gpu_util_available = false;
    snap->gpu_util_pct = 0.0;

    if (devfreq_glob == NULL) {
        return;
    }

    glob_t g;
    memset(&g, 0, sizeof(g));
    if (glob(devfreq_glob, 0, NULL, &g) != 0) {
        globfree(&g);
        return;
    }

    for (size_t i = 0u; i < g.gl_pathc; ++i) {
        if (!is_panfrost_devfreq_dir(g.gl_pathv[i])) {
            continue;
        }
        char freq_path[512];
        uint64_t hz = 0u;
        if (path_join_2(freq_path, sizeof(freq_path), g.gl_pathv[i], "cur_freq") &&
            read_u64_file(freq_path, &hz) && hz > 0u) {
            snap->gpu_freq_available = true;
            snap->gpu_freq_hz = hz;
        }

        /* Only accept real GPU_ACTIVE / busy percentage counters if exposed */
        static const char* const util_files[] = {
            "GPU_ACTIVE",
            "gpu_active",
            "device/GPU_ACTIVE",
            "device/gpu_active",
            "gpu_busy_percent"
        };
        for (size_t u = 0u; u < sizeof(util_files) / sizeof(util_files[0]); ++u) {
            char util_path[512];
            uint64_t pct = 0u;
            if (path_join_2(util_path, sizeof(util_path), g.gl_pathv[i], util_files[u]) &&
                read_u64_file(util_path, &pct) && pct <= 100u) {
                snap->gpu_util_available = true;
                snap->gpu_util_pct = (double)pct;
                break;
            }
        }
        break;
    }

    globfree(&g);
}

void rgds_perf_overlay_set_enabled(rgds_menu_ctx_t* ctx, bool enabled) {
    if (ctx == NULL) {
        return;
    }
    if (ctx->perf.enabled == enabled) {
        return;
    }
    ctx->perf.enabled = enabled;
    ctx->perf.have_prev = false;
    ctx->perf.have_snapshot = false;
    memset(&ctx->perf.snapshot, 0, sizeof(ctx->perf.snapshot));
}

bool rgds_perf_overlay_is_enabled(const rgds_menu_ctx_t* ctx) {
    return (ctx != NULL) && ctx->perf.enabled;
}

void rgds_perf_overlay_set_sysfs_paths(
    rgds_menu_ctx_t* ctx,
    const rgds_perf_sysfs_paths_t* paths) {
    if (ctx == NULL || paths == NULL) {
        return;
    }
    if (paths->proc_stat != NULL) ctx->perf.paths.proc_stat = paths->proc_stat;
    if (paths->proc_meminfo != NULL) ctx->perf.paths.proc_meminfo = paths->proc_meminfo;
    if (paths->proc_self_status != NULL) ctx->perf.paths.proc_self_status = paths->proc_self_status;
    if (paths->cpufreq_glob != NULL) ctx->perf.paths.cpufreq_glob = paths->cpufreq_glob;
    if (paths->thermal_glob != NULL) ctx->perf.paths.thermal_glob = paths->thermal_glob;
    if (paths->devfreq_glob != NULL) ctx->perf.paths.devfreq_glob = paths->devfreq_glob;
    if (paths->fdinfo_glob != NULL) ctx->perf.paths.fdinfo_glob = paths->fdinfo_glob;
}

rgds_status_t rgds_perf_overlay_sample(
    rgds_menu_ctx_t* ctx,
    const rgds_perf_telemetry_input_t* input,
    rgds_perf_snapshot_t* out_snapshot) {
    if (ctx == NULL || !ctx->initialized || input == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!ctx->perf.enabled) {
        return RGDS_OK;
    }

    /* Strict 1 Hz cadence: avoid procfs/sysfs overhead between 1-second ticks */
    if (ctx->perf.have_prev && input->now_ns >= ctx->perf.prev_sample_ns &&
        (input->now_ns - ctx->perf.prev_sample_ns) < NS_PER_SEC) {
        if (out_snapshot != NULL && ctx->perf.have_snapshot) {
            *out_snapshot = ctx->perf.snapshot;
        }
        return RGDS_OK;
    }

    rgds_perf_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.sample_ns = input->now_ns;
    snap.valid = true;
    snap.audio_valid = input->audio_valid;
    snap.audio_underruns = input->audio_underruns;
    snap.audio_drops = input->audio_drops;

    rgds_perf_cpu_raw_t cur_total;
    rgds_perf_cpu_raw_t cur_cores[RGDS_PERF_OVERLAY_MAX_CORES];
    uint32_t core_count = 0u;
    sample_proc_stat(ctx->perf.paths.proc_stat, &cur_total, cur_cores, &core_count);

    if (ctx->perf.have_prev && input->now_ns > ctx->perf.prev_sample_ns) {
        uint64_t dt_ns = input->now_ns - ctx->perf.prev_sample_ns;
        double dt_sec = (double)dt_ns / (double)NS_PER_SEC;
        if (input->rendered_frames >= ctx->perf.prev_rendered_frames) {
            snap.fps = (double)(input->rendered_frames - ctx->perf.prev_rendered_frames) / dt_sec;
        }
        if (input->swapped_frames >= ctx->perf.prev_swapped_frames) {
            snap.swap_hz = (double)(input->swapped_frames - ctx->perf.prev_swapped_frames) / dt_sec;
        }
        if (input->logic_ticks >= ctx->perf.prev_logic_ticks) {
            snap.logic_hz = (double)(input->logic_ticks - ctx->perf.prev_logic_ticks) / dt_sec;
        }
        snap.frame_time_ms = (input->frame_time_ms > 0.0)
            ? input->frame_time_ms
            : ((snap.fps > 0.0) ? (1000.0 / snap.fps) : 0.0);

        snap.cpu_total_available = compute_cpu_pct(
            &ctx->perf.prev_cpu_total, &cur_total, &snap.cpu_total_pct);
        snap.cpu_core_count = core_count;
        for (uint32_t i = 0u; i < core_count && i < RGDS_PERF_OVERLAY_MAX_CORES; ++i) {
            snap.cpu_core_available[i] = compute_cpu_pct(
                &ctx->perf.prev_cpu_cores[i], &cur_cores[i], &snap.cpu_core_pct[i]);
        }
    } else {
        snap.frame_time_ms = input->frame_time_ms;
        snap.cpu_core_count = core_count;
    }

    sample_cpu_freqs(ctx->perf.paths.cpufreq_glob, &snap);
    sample_thermals(ctx->perf.paths.thermal_glob, &snap);
    sample_memory(&ctx->perf.paths, &snap);
    sample_panfrost_gpu(ctx->perf.paths.devfreq_glob, &snap);

    ctx->perf.prev_sample_ns = input->now_ns;
    ctx->perf.prev_logic_ticks = input->logic_ticks;
    ctx->perf.prev_rendered_frames = input->rendered_frames;
    ctx->perf.prev_swapped_frames = input->swapped_frames;
    ctx->perf.prev_cpu_total = cur_total;
    memcpy(ctx->perf.prev_cpu_cores, cur_cores, sizeof(cur_cores));
    ctx->perf.have_prev = true;
    ctx->perf.have_snapshot = true;
    ctx->perf.snapshot = snap;
    ctx->perf.sample_count++;

    if (out_snapshot != NULL) {
        *out_snapshot = snap;
    }
    return RGDS_OK;
}

const rgds_perf_snapshot_t* rgds_perf_overlay_get_snapshot(const rgds_menu_ctx_t* ctx) {
    if (ctx == NULL || !ctx->perf.enabled || !ctx->perf.have_snapshot) {
        return NULL;
    }
    return &ctx->perf.snapshot;
}

size_t rgds_perf_overlay_format_snapshot(
    const rgds_perf_snapshot_t* snap,
    char lines[][RGDS_PERF_OVERLAY_COLS + 1],
    size_t max_lines) {
    if (snap == NULL || lines == NULL || max_lines == 0u) {
        return 0u;
    }
    size_t r = 0u;

    if (r < max_lines) {
        snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                 "FPS %.1f FT %.1fMS LOG %.1fHZ",
                 snap->fps, snap->frame_time_ms, snap->logic_hz);
    }
    if (r < max_lines) {
        if (snap->cpu_total_available) {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                     "CPU %.0f%% CORES %u", snap->cpu_total_pct, snap->cpu_core_count);
        } else {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                     "CPU N/A CORES %u", snap->cpu_core_count);
        }
    }
    if (r < max_lines) {
        char c0[8], c1[8], c2[8], c3[8];
        if (snap->cpu_core_available[0]) snprintf(c0, sizeof(c0), "%.0f%%", snap->cpu_core_pct[0]); else copy_str(c0, sizeof(c0), "N/A");
        if (snap->cpu_core_available[1]) snprintf(c1, sizeof(c1), "%.0f%%", snap->cpu_core_pct[1]); else copy_str(c1, sizeof(c1), "N/A");
        if (snap->cpu_core_available[2]) snprintf(c2, sizeof(c2), "%.0f%%", snap->cpu_core_pct[2]); else copy_str(c2, sizeof(c2), "N/A");
        if (snap->cpu_core_available[3]) snprintf(c3, sizeof(c3), "%.0f%%", snap->cpu_core_pct[3]); else copy_str(c3, sizeof(c3), "N/A");
        snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                 "C0 %s C1 %s C2 %s C3 %s", c0, c1, c2, c3);
    }
    if (r < max_lines) {
        if (snap->cpu_freq_count > 0u) {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                     "CPU0 %lluMHZ", (unsigned long long)(snap->cpu_freq_khz[0] / 1000u));
        } else {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u, "CPU FREQ N/A");
        }
    }
    if (r < max_lines) {
        char util_buf[12], freq_buf[24];
        if (snap->gpu_util_available) {
            snprintf(util_buf, sizeof(util_buf), "%.0f%%", snap->gpu_util_pct);
        } else {
            copy_str(util_buf, sizeof(util_buf), "N/A");
        }
        if (snap->gpu_freq_available) {
            snprintf(freq_buf, sizeof(freq_buf), "%lluMHZ", (unsigned long long)(snap->gpu_freq_hz / 1000000u));
        } else {
            copy_str(freq_buf, sizeof(freq_buf), "N/A");
        }
        snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                 "GPU %s CLK %s", util_buf, freq_buf);
    }
    if (r < max_lines) {
        char ct[10], gt[10];
        if (snap->cpu_temp_available) snprintf(ct, sizeof(ct), "%.1fC", snap->cpu_temp_c); else copy_str(ct, sizeof(ct), "N/A");
        if (snap->gpu_temp_available) snprintf(gt, sizeof(gt), "%.1fC", snap->gpu_temp_c); else copy_str(gt, sizeof(gt), "N/A");
        snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u, "TEMP CPU %s GPU %s", ct, gt);
    }
    if (r < max_lines) {
        if (snap->ram_available) {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                     "RAM %.0f/%.0fM RSS %.0fM",
                     snap->ram_used_mib, snap->ram_total_mib, snap->process_rss_mib);
        } else {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u, "RAM N/A");
        }
    }
    if (r < max_lines) {
        if (snap->audio_valid) {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u,
                     "AUD UND %u DROP %u", snap->audio_underruns, snap->audio_drops);
        } else {
            snprintf(lines[r++], RGDS_PERF_OVERLAY_COLS + 1u, "AUD UND N/A");
        }
    }

    return r;
}

rgds_status_t rgds_perf_overlay_render_rgba(
    const rgds_perf_snapshot_t* snap,
    uint8_t* rgba,
    int32_t width,
    int32_t height) {
    if (snap == NULL || rgba == NULL || width < RGDS_PERF_OVERLAY_W || height < RGDS_PERF_OVERLAY_H) {
        return RGDS_ERR_INVALID_ARG;
    }

    draw_rect_rgba(rgba, width, height, 4, 4, RGDS_PERF_OVERLAY_W, RGDS_PERF_OVERLAY_H, 0x0C1114u, 220u);

    char lines[RGDS_PERF_OVERLAY_ROWS][RGDS_PERF_OVERLAY_COLS + 1];
    size_t count = rgds_perf_overlay_format_snapshot(snap, lines, RGDS_PERF_OVERLAY_ROWS);
    for (size_t i = 0u; i < count; ++i) {
        uint32_t color = (i == 0u) ? 0xFAD773u : 0xB4F0BEu;
        draw_text_rgba(rgba, width, height, 8, 8 + (int32_t)i * 9, lines[i], color);
    }

    return RGDS_OK;
}
