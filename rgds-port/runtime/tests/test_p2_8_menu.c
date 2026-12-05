#define _POSIX_C_SOURCE 200809L

#include "rgds_menu_overlay.h"
#include "rgds_runtime.h"
#include "rgds_save.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            abort();                                                        \
        }                                                                   \
    } while (0)

static void rm_rf_test_dir(const char* dir) {
    char cmd[600];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    (void)system(cmd);
}

static void write_text_file(const char* path, const char* content) {
    FILE* f = fopen(path, "w");
    CHECK(f != NULL);
    fputs(content, f);
    fclose(f);
}

static void read_file_bytes(const char* path, uint8_t* out, size_t max_len, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL);
    *out_len = fread(out, 1u, max_len, f);
    fclose(f);
}

static void test_categories_and_presets(void) {
    const char* expected[RGDS_MENU_CAT_COUNT] = {
        "GRAPHICS",
        "PERFORMANCE",
        "AUDIO",
        "CONTROLS",
        "SAVES",
        "INTERFACE",
        "OPTIONAL FIXES",
        "TECHNICAL INFO"
    };
    for (int i = 0; i < RGDS_MENU_CAT_COUNT; ++i) {
        CHECK(strcmp(rgds_menu_category_name((rgds_menu_category_t)i), expected[i]) == 0);
    }
    CHECK(strcmp(rgds_menu_category_name((rgds_menu_category_t)99), "UNKNOWN") == 0);

    int32_t w = 0, h = 0;
    CHECK(rgds_menu_resolution_size(0, &w, &h) && w == 320 && h == 240);
    CHECK(rgds_menu_resolution_size(1, &w, &h) && w == 480 && h == 360);
    CHECK(rgds_menu_resolution_size(2, &w, &h) && w == 640 && h == 480);
    CHECK(rgds_menu_resolution_size(3, &w, &h) && w == 1024 && h == 768);
    CHECK(!rgds_menu_resolution_size(4, &w, &h));

    CHECK(rgds_menu_fps_preset(0) == 20u);
    CHECK(rgds_menu_fps_preset(1) == 30u);
    CHECK(rgds_menu_fps_preset(2) == 60u);
}

typedef struct game_opt_hook_state_s {
    int32_t last_committed;
    int32_t commit_count;
} game_opt_hook_state_t;

static bool game_opt_validate_even(int32_t value, void* user_ctx) {
    (void)user_ctx;
    return (value % 2) == 0;
}

static void game_opt_commit_cb(int32_t value, void* user_ctx) {
    game_opt_hook_state_t* st = (game_opt_hook_state_t*)user_ctx;
    st->last_committed = value;
    st->commit_count++;
}

static void test_game_option_registration_and_caps(void) {
    rgds_menu_ctx_t ctx;
    CHECK(rgds_menu_init(&ctx) == RGDS_OK);

    /* Core must have no hardcoded game-specific options */
    ctx.category = RGDS_MENU_CAT_OPTIONAL_FIXES;
    rgds_menu_row_t rows[RGDS_MENU_MAX_TOTAL_ROWS];
    CHECK(rgds_menu_get_rows(&ctx, rows, RGDS_MENU_MAX_TOTAL_ROWS) == 0u);

    game_opt_hook_state_t hook_st = {0};
    static const char* const speed_labels[] = { "NORMAL", "FAST", "INSTANT" };
    rgds_menu_game_option_desc_t desc1 = {
        .key = "custom_text_speed",
        .label = "CUSTOM TEXT SPEED",
        .help = "GAME-SPECIFIC TEXT SPEED.",
        .category = RGDS_MENU_CAT_OPTIONAL_FIXES,
        .min_value = 0,
        .max_value = 2,
        .step = 1,
        .default_value = 0,
        .vanilla_value = 0,
        .value_labels = speed_labels,
        .value_label_count = 3u,
        .validate = NULL,
        .commit = game_opt_commit_cb,
        .user_ctx = &hook_st
    };
    int32_t id1 = -1;
    CHECK(rgds_menu_register_game_option(&ctx, &desc1, &id1) == RGDS_OK);
    CHECK(id1 == 0);
    /* Duplicate key rejected */
    CHECK(rgds_menu_register_game_option(&ctx, &desc1, NULL) == RGDS_ERR_ALREADY_INIT);

    rgds_menu_game_option_desc_t desc2 = {
        .key = "custom_even_param",
        .label = "CUSTOM EVEN PARAM",
        .help = "ONLY EVEN VALUES ALLOWED.",
        .category = RGDS_MENU_CAT_OPTIONAL_FIXES,
        .min_value = 0,
        .max_value = 6,
        .step = 1,
        .default_value = 2,
        .vanilla_value = 0,
        .validate = game_opt_validate_even,
        .commit = game_opt_commit_cb,
        .user_ctx = &hook_st
    };
    int32_t id2 = -1;
    CHECK(rgds_menu_register_game_option(&ctx, &desc2, &id2) == RGDS_OK);
    CHECK(id2 == 1);

    CHECK(rgds_menu_get_rows(&ctx, rows, RGDS_MENU_MAX_TOTAL_ROWS) == 2u);
    CHECK(rows[0].is_game_option && strcmp(rows[0].detail, "NORMAL") == 0);

    /* Capability gating: disable RGDS_CAP_DITHER and verify Graphics rows & preset lock */
    rgds_menu_set_capabilities(&ctx, RGDS_CAP_ALL & ~RGDS_CAP_DITHER);
    ctx.category = RGDS_MENU_CAT_GRAPHICS;
    size_t gfx_n = rgds_menu_get_rows(&ctx, rows, RGDS_MENU_MAX_TOTAL_ROWS);
    CHECK(gfx_n == 3u); /* resolution, filter_mode, filter_intensity (dither hidden) */
    for (size_t i = 0u; i < gfx_n; ++i) {
        CHECK(rows[i].option_id != RGDS_OPT_DITHER);
    }

    /* Mutating a non-capable option in candidate must be rejected */
    rgds_menu_settings_t bad_cand = ctx.live;
    bad_cand.core_values[RGDS_OPT_DITHER] = 0;
    CHECK(!rgds_menu_validate_candidate(&ctx, &bad_cand));

    rgds_menu_shutdown(&ctx);
}

static void test_visual_filters(void) {
    uint8_t img[4 * 4 * 4];
    for (size_t i = 0u; i < sizeof(img); i += 4u) {
        img[i + 0u] = 200u;
        img[i + 1u] = 200u;
        img[i + 2u] = 200u;
        img[i + 3u] = 255u;
    }

    uint8_t copy[sizeof(img)];
    memcpy(copy, img, sizeof(img));
    CHECK(rgds_menu_apply_visual_filter(copy, 4, 4, RGDS_FILTER_NONE, 4) == RGDS_OK);
    CHECK(memcmp(copy, img, sizeof(img)) == 0);

    /* Scanlines: even rows (y=0,2) untouched, odd rows (y=1,3) darkened */
    CHECK(rgds_menu_apply_visual_filter(copy, 4, 4, RGDS_FILTER_SCANLINES, 4) == RGDS_OK);
    CHECK(copy[0] == 200u);
    CHECK(copy[(1 * 4 + 0) * 4] < 130u);

    /* Light CRT: RGB triad channel attenuation on top of mild scanline */
    memcpy(copy, img, sizeof(img));
    CHECK(rgds_menu_apply_visual_filter(copy, 4, 4, RGDS_FILTER_LIGHT_CRT, 4) == RGDS_OK);
    /* x=0 on row 0: R preserved, G & B attenuated */
    CHECK(copy[0] == 200u && copy[1] < 200u && copy[2] < 200u);
    /* x=1 on row 0: G preserved, R & B attenuated */
    CHECK(copy[4 + 1] == 200u && copy[4 + 0] < 200u && copy[4 + 2] < 200u);
}

static bool reject_480_resolution(const rgds_menu_settings_t* cand, void* user_ctx) {
    (void)user_ctx;
    return cand->core_values[RGDS_OPT_RESOLUTION] != 1;
}

static void dummy_main_entry(void* arg) {
    (void)arg;
}

static void test_navigation_and_atomic_persistence(void) {
    char dir[] = "/tmp/rgds_p2_8_test_XXXXXX";
    CHECK(mkdtemp(dir) != NULL);

    rgds_runtime_ctx_t* rt = rgds_runtime_create();
    CHECK(rt != NULL);

    rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(rgds_game_descriptor_t),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_DUAL_SCREEN,
        .title_id = "p2_8_test",
        .title_name = "P2.8 Menu Test",
        .main_entry = dummy_main_entry
    };

    rgds_menu_ctx_t ctx;
    CHECK(rgds_menu_init(&ctx) == RGDS_OK);
    CHECK(rgds_menu_subsystem_register(rt, &ctx) == RGDS_OK);
    CHECK(rgds_runtime_init(rt, &game) == RGDS_OK);

    const rgds_menu_vtable_t* vt = (const rgds_menu_vtable_t*)rgds_runtime_get_vtable(rt, RGDS_SUBSYS_MENU);
    CHECK(vt != NULL && vt->handle_event != NULL && vt->render_overlay != NULL);
    CHECK(vt->render_overlay(&ctx) == RGDS_OK);
    CHECK(ctx.overlay_render_count == 1u);

    game_opt_hook_state_t hook_st = {0};
    rgds_menu_game_option_desc_t gopt = {
        .key = "game_fix_a",
        .label = "GAME FIX A",
        .help = "TEST GAME OPTION.",
        .category = RGDS_MENU_CAT_OPTIONAL_FIXES,
        .min_value = 0,
        .max_value = 1,
        .step = 1,
        .default_value = 0,
        .vanilla_value = 0,
        .commit = game_opt_commit_cb,
        .user_ctx = &hook_st
    };
    int32_t gid = -1;
    CHECK(rgds_menu_register_game_option(&ctx, &gopt, &gid) == RGDS_OK);

    /* Open via vtable event, navigate & modify resolution and game option */
    CHECK(vt->handle_event(&ctx, RGDS_MENU_EVT_OPEN) == RGDS_OK);
    CHECK(rgds_menu_is_open(&ctx));

    /* Resolution default=2 (640x480), step +1 -> 3 (1024x768) */
    CHECK(rgds_menu_nav(&ctx, 0, 0, 1, RGDS_MENU_ACT_NONE, dir, NULL, NULL) == RGDS_OK);
    CHECK(ctx.draft.core_values[RGDS_OPT_RESOLUTION] == 3);

    /* Tap Optional Fixes tab (cat 6: col=2, row=1 -> x=4+2*79+10=172, y=6+17+5=28) */
    CHECK(rgds_menu_tap(&ctx, 172, 28, dir, NULL, NULL) == RGDS_OK);
    CHECK(ctx.category == RGDS_MENU_CAT_OPTIONAL_FIXES);
    /* Tap toggle on row 0 (x=270, y=55) */
    CHECK(rgds_menu_tap(&ctx, 270, 55, dir, NULL, NULL) == RGDS_OK);
    CHECK(ctx.draft.game_values[gid] == 1);

    /* Render 320x240 menu buffer */
    uint8_t rgba[RGDS_MENU_WIDTH * RGDS_MENU_HEIGHT * 4u];
    memset(rgba, 0, sizeof(rgba));
    CHECK(rgds_menu_draw(&ctx, rgba, sizeof(rgba)) == RGDS_OK);
    CHECK(rgba[3] == 255u);

    /* Apply & save atomically via tap on APPLY button (x=260, y=215) */
    CHECK(rgds_menu_tap(&ctx, 260, 215, dir, NULL, NULL) == RGDS_OK);
    CHECK(!rgds_menu_is_open(&ctx));
    CHECK(ctx.live.core_values[RGDS_OPT_RESOLUTION] == 3);
    CHECK(ctx.live.game_values[gid] == 1);
    CHECK(hook_st.commit_count == 1 && hook_st.last_committed == 1);

    /* Snapshot saved file bytes before invalid-candidate test */
    char cfg_path[512];
    snprintf(cfg_path, sizeof(cfg_path), "%s/rgds_config.bin", dir);
    uint8_t saved_before[2048];
    size_t saved_before_len = 0u;
    read_file_bytes(cfg_path, saved_before, sizeof(saved_before), &saved_before_len);
    CHECK(saved_before_len > 0u);

    /* Invalid candidate 1: out-of-bounds value */
    rgds_menu_open(&ctx);
    ctx.draft.core_values[RGDS_OPT_VOL_MASTER] = 999;
    CHECK(rgds_menu_apply_and_save(&ctx, dir, NULL, NULL) == RGDS_ERR_INVALID_ARG);
    CHECK(ctx.last_error == RGDS_MENU_ERR_INVALID_CANDIDATE);
    CHECK(ctx.live.core_values[RGDS_OPT_VOL_MASTER] == 100);

    /* Invalid candidate 2: rejected by apply_fn */
    ctx.draft = ctx.live;
    ctx.draft.core_values[RGDS_OPT_RESOLUTION] = 1; /* 480x360 rejected by callback */
    CHECK(rgds_menu_apply_and_save(&ctx, dir, reject_480_resolution, NULL) == RGDS_ERR_BAD_STATE);
    CHECK(ctx.live.core_values[RGDS_OPT_RESOLUTION] == 3);

    /* Verify saved file on disk was NOT corrupted or modified */
    uint8_t saved_after[2048];
    size_t saved_after_len = 0u;
    read_file_bytes(cfg_path, saved_after, sizeof(saved_after), &saved_after_len);
    CHECK(saved_after_len == saved_before_len);
    CHECK(memcmp(saved_before, saved_after, saved_before_len) == 0);

    /* Reload into a fresh context and verify persistence */
    rgds_menu_ctx_t ctx2;
    CHECK(rgds_menu_init(&ctx2) == RGDS_OK);
    CHECK(rgds_menu_register_game_option(&ctx2, &gopt, NULL) == RGDS_OK);
    bool recovered = false;
    CHECK(rgds_menu_load(&ctx2, dir, &recovered) == RGDS_OK);
    CHECK(!recovered);
    int32_t res_val = -1, game_val = -1;
    CHECK(rgds_menu_get_core_option(&ctx2, RGDS_OPT_RESOLUTION, &res_val) == RGDS_OK);
    CHECK(rgds_menu_get_game_option(&ctx2, 0, &game_val) == RGDS_OK);
    CHECK(res_val == 3 && game_val == 1);

    rgds_menu_shutdown(&ctx2);
    CHECK(rgds_runtime_shutdown(rt) == RGDS_OK);
    rgds_runtime_destroy(rt);
    rm_rf_test_dir(dir);
}

static void test_perf_overlay_1hz_and_gpu_honesty(void) {
    char sysdir[] = "/tmp/rgds_p2_8_sys_XXXXXX";
    CHECK(mkdtemp(sysdir) != NULL);

    char p_stat[512], p_mem[512], p_self[512];
    char d_cpufreq[512], d_thermal[512], d_devfreq[512], d_panfrost[512];
    snprintf(p_stat, sizeof(p_stat), "%s/proc_stat", sysdir);
    snprintf(p_mem, sizeof(p_mem), "%s/proc_meminfo", sysdir);
    snprintf(p_self, sizeof(p_self), "%s/proc_self_status", sysdir);
    snprintf(d_cpufreq, sizeof(d_cpufreq), "%s/cpufreq", sysdir);
    snprintf(d_thermal, sizeof(d_thermal), "%s/thermal", sysdir);
    snprintf(d_devfreq, sizeof(d_devfreq), "%s/devfreq", sysdir);
    snprintf(d_panfrost, sizeof(d_panfrost), "%s/devfreq/ff9a0000.gpu", sysdir);
    CHECK(mkdir(d_cpufreq, 0755) == 0);
    CHECK(mkdir(d_thermal, 0755) == 0);
    CHECK(mkdir(d_devfreq, 0755) == 0);
    CHECK(mkdir(d_panfrost, 0755) == 0);

    char f_tmp[1088];
    snprintf(f_tmp, sizeof(f_tmp), "%s/policy0_cur", d_cpufreq);
    write_text_file(f_tmp, "1800000\n");

    char d_tz0[1024], d_tz1[1024];
    snprintf(d_tz0, sizeof(d_tz0), "%s/thermal_zone0", d_thermal);
    snprintf(d_tz1, sizeof(d_tz1), "%s/thermal_zone1", d_thermal);
    CHECK(mkdir(d_tz0, 0755) == 0);
    CHECK(mkdir(d_tz1, 0755) == 0);
    snprintf(f_tmp, sizeof(f_tmp), "%s/type", d_tz0); write_text_file(f_tmp, "cpu-thermal\n");
    snprintf(f_tmp, sizeof(f_tmp), "%s/temp", d_tz0); write_text_file(f_tmp, "46500\n");
    snprintf(f_tmp, sizeof(f_tmp), "%s/type", d_tz1); write_text_file(f_tmp, "gpu-thermal\n");
    snprintf(f_tmp, sizeof(f_tmp), "%s/temp", d_tz1); write_text_file(f_tmp, "44200\n");

    write_text_file(p_mem, "MemTotal:        2048000 kB\nMemAvailable:    1024000 kB\n");
    write_text_file(p_self, "VmRSS:             65536 kB\n");
    write_text_file(p_stat,
        "cpu  1000 0 500 8500 0 0 0 0 0 0\n"
        "cpu0 250 0 125 2125 0 0 0 0 0 0\n"
        "cpu1 250 0 125 2125 0 0 0 0 0 0\n"
        "cpu2 250 0 125 2125 0 0 0 0 0 0\n"
        "cpu3 250 0 125 2125 0 0 0 0 0 0\n");

    /* Panfrost devfreq exposes cur_freq ONLY (no GPU_ACTIVE counter!) */
    snprintf(f_tmp, sizeof(f_tmp), "%s/name", d_panfrost);
    write_text_file(f_tmp, "panfrost\n");
    snprintf(f_tmp, sizeof(f_tmp), "%s/cur_freq", d_panfrost);
    write_text_file(f_tmp, "600000000\n");

    rgds_menu_ctx_t ctx;
    CHECK(rgds_menu_init(&ctx) == RGDS_OK);
    rgds_perf_overlay_set_enabled(&ctx, true);

    char glob_cpufreq[1024], glob_thermal[1024], glob_devfreq[1024];
    snprintf(glob_cpufreq, sizeof(glob_cpufreq), "%s/policy*_cur", d_cpufreq);
    snprintf(glob_thermal, sizeof(glob_thermal), "%s/thermal_zone*", d_thermal);
    snprintf(glob_devfreq, sizeof(glob_devfreq), "%s/*", d_devfreq);

    rgds_perf_sysfs_paths_t paths = {
        .proc_stat = p_stat,
        .proc_meminfo = p_mem,
        .proc_self_status = p_self,
        .cpufreq_glob = glob_cpufreq,
        .thermal_glob = glob_thermal,
        .devfreq_glob = glob_devfreq
    };
    rgds_perf_overlay_set_sysfs_paths(&ctx, &paths);

    /* Sample 0 at t=1.0s */
    rgds_perf_telemetry_input_t in0 = {
        .now_ns = UINT64_C(1000000000),
        .logic_ticks = 100u,
        .rendered_frames = 300u,
        .swapped_frames = 300u,
        .frame_time_ms = 16.6,
        .audio_underruns = 2u,
        .audio_drops = 1u,
        .audio_valid = true
    };
    rgds_perf_snapshot_t snap;
    CHECK(rgds_perf_overlay_sample(&ctx, &in0, &snap) == RGDS_OK);
    CHECK(ctx.perf.sample_count == 1u);

    /* Sub-second call at t=1.5s must be throttled (1 Hz) */
    rgds_perf_telemetry_input_t in_mid = in0;
    in_mid.now_ns = UINT64_C(1500000000);
    in_mid.rendered_frames = 330u;
    CHECK(rgds_perf_overlay_sample(&ctx, &in_mid, &snap) == RGDS_OK);
    CHECK(ctx.perf.sample_count == 1u);

    /* Update /proc/stat for t=2.0s sample (20% busy on cpu0..3) */
    write_text_file(p_stat,
        "cpu  1200 0 600 9700 0 0 0 0 0 0\n"
        "cpu0 300 0 150 2425 0 0 0 0 0 0\n"
        "cpu1 300 0 150 2425 0 0 0 0 0 0\n"
        "cpu2 300 0 150 2425 0 0 0 0 0 0\n"
        "cpu3 300 0 150 2425 0 0 0 0 0 0\n");

    rgds_perf_telemetry_input_t in1 = {
        .now_ns = UINT64_C(2000000000),
        .logic_ticks = 120u,
        .rendered_frames = 360u,
        .swapped_frames = 360u,
        .frame_time_ms = 0.0,
        .audio_underruns = 2u,
        .audio_drops = 1u,
        .audio_valid = true
    };
    CHECK(rgds_perf_overlay_sample(&ctx, &in1, &snap) == RGDS_OK);
    CHECK(ctx.perf.sample_count == 2u);

    CHECK(fabs(snap.fps - 60.0) < 0.01);
    CHECK(fabs(snap.logic_hz - 20.0) < 0.01);
    CHECK(fabs(snap.frame_time_ms - (1000.0 / 60.0)) < 0.1);
    CHECK(snap.cpu_total_available && fabs(snap.cpu_total_pct - 20.0) < 0.1);
    CHECK(snap.cpu_core_count == 4u);
    CHECK(snap.cpu_freq_count == 1u && snap.cpu_freq_khz[0] == 1800000u);
    CHECK(snap.cpu_temp_available && fabs(snap.cpu_temp_c - 46.5) < 0.01);
    CHECK(snap.gpu_temp_available && fabs(snap.gpu_temp_c - 44.2) < 0.01);
    CHECK(snap.ram_available && fabs(snap.ram_total_mib - 2000.0) < 0.1);
    CHECK(snap.audio_valid && snap.audio_underruns == 2u && snap.audio_drops == 1u);

    /* CRITICAL CHECK: gpu_freq_hz is 600 MHz, GPU_ACTIVE is absent -> gpu_util_available MUST be false! */
    CHECK(snap.gpu_freq_available && snap.gpu_freq_hz == UINT64_C(600000000));
    CHECK(!snap.gpu_util_available);
    CHECK(snap.gpu_util_pct == 0.0);

    char lines[RGDS_PERF_OVERLAY_ROWS][RGDS_PERF_OVERLAY_COLS + 1];
    size_t nlines = rgds_perf_overlay_format_snapshot(&snap, lines, RGDS_PERF_OVERLAY_ROWS);
    CHECK(nlines >= 6u);
    /* Formatted GPU line must explicitly show N/A for utilization while showing 600MHZ clock */
    CHECK(strstr(lines[4], "GPU N/A CLK 600MHZ") != NULL);

    /* Now expose real GPU_ACTIVE counter and verify gpu_util_available becomes true */
    snprintf(f_tmp, sizeof(f_tmp), "%s/GPU_ACTIVE", d_panfrost);
    write_text_file(f_tmp, "42\n");
    rgds_perf_telemetry_input_t in2 = in1;
    in2.now_ns = UINT64_C(3000000000);
    in2.logic_ticks = 140u;
    in2.rendered_frames = 420u;
    in2.swapped_frames = 420u;
    CHECK(rgds_perf_overlay_sample(&ctx, &in2, &snap) == RGDS_OK);
    CHECK(snap.gpu_freq_available && snap.gpu_freq_hz == UINT64_C(600000000));
    CHECK(snap.gpu_util_available && fabs(snap.gpu_util_pct - 42.0) < 0.01);

    uint8_t overlay_rgba[256 * 200 * 4];
    memset(overlay_rgba, 0, sizeof(overlay_rgba));
    CHECK(rgds_perf_overlay_render_rgba(&snap, overlay_rgba, 256, 200) == RGDS_OK);

    rgds_menu_shutdown(&ctx);
    rm_rf_test_dir(sysdir);
}

int main(void) {
    test_categories_and_presets();
    test_game_option_registration_and_caps();
    test_visual_filters();
    test_navigation_and_atomic_persistence();
    test_perf_overlay_1hz_and_gpu_honesty();
    printf("test_p2_8_menu: PASS\n");
    return 0;
}
