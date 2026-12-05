#include "rgds_presentation.h"
#include "rgds_core_subsystem.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct mock_draw_call_s {
    uint32_t image;
    rgds_dobra_rect_t dst;
    int clear;
} mock_draw_call_t;

typedef struct mock_backend_s {
    int fail_draw_on; /* 0=none, 1=first, 2=second */
    int fail_swap;
    int draw_count;
    int swap_count;
    mock_draw_call_t calls[4];
} mock_backend_t;

static int mock_draw(void* user, const rgds_dobra_layer_t* layer, rgds_dobra_rect_t dst, int clear) {
    mock_backend_t* b = (mock_backend_t*)user;
    b->draw_count++;
    if (b->fail_draw_on == b->draw_count) {
        return 0;
    }
    if (b->draw_count <= 4) {
        b->calls[b->draw_count - 1].image = layer->image;
        b->calls[b->draw_count - 1].dst = dst;
        b->calls[b->draw_count - 1].clear = clear;
    }
    return 1;
}

static int mock_swap(void* user) {
    mock_backend_t* b = (mock_backend_t*)user;
    b->swap_count++;
    return b->fail_swap ? 0 : 1;
}

static uint64_t mock_clock(void* user) {
    uint64_t* t = (uint64_t*)user;
    *t += 1000u;
    return *t;
}

typedef struct game_bottom_state_s {
    uint32_t layer_image;
    int calls;
    int last_touch_event;
    int last_touch_x;
    int last_touch_y;
} game_bottom_state_t;

static rgds_status_t game_bottom_cb(
    void* user_ctx,
    uint64_t now_ns,
    rgds_dobra_layer_t* out_layer,
    int* out_updated) {
    (void)now_ns;
    game_bottom_state_t* s = (game_bottom_state_t*)user_ctx;
    s->calls++;
    *out_layer = (rgds_dobra_layer_t){
        .image = s->layer_image,
        .aspect_w = 4,
        .aspect_h = 3,
        .linear = 0
    };
    *out_updated = 1;
    return RGDS_OK;
}

static void game_touch_cb(void* user_ctx, int event, int panel_x, int panel_y) {
    game_bottom_state_t* s = (game_bottom_state_t*)user_ctx;
    s->last_touch_event = event;
    s->last_touch_x = panel_x;
    s->last_touch_y = panel_y;
}

typedef struct rumble_log_s {
    int count;
    uint16_t low;
    uint16_t high;
    uint32_t ms;
} rumble_log_t;

static void mock_rumble(void* user_ctx, uint16_t low, uint16_t high, uint32_t ms) {
    rumble_log_t* log = (rumble_log_t*)user_ctx;
    log->count++;
    log->low = low;
    log->high = high;
    log->ms = ms;
}

static void test_dobra_present_and_swap_latch(void) {
    const rgds_dobra_backend_t backend = { .draw = mock_draw, .swap = mock_swap };
    const rgds_dobra_layer_t top = { .image = 10u, .aspect_w = 4, .aspect_h = 3, .linear = 1 };
    const rgds_dobra_layer_t bot = { .image = 20u, .aspect_w = 4, .aspect_h = 3, .linear = 0 };

    uint64_t clock_val = 10000u;
    rgds_dobra_output_t out = {
        .clock_ns = mock_clock,
        .clock_user = &clock_val
    };
    mock_backend_t mb = {0};

    /* Valid dual-screen stacked presentation */
    rgds_dobra_result_t r = rgds_dobra_present(
        &out, 640, 960, 640, 480, &top, &bot, &backend, &mb);
    assert(r == RGDS_DOBRA_OK);
    assert(out.submitted == 1u);
    assert(out.swap_failed == 0);
    assert(mb.draw_count == 2);
    assert(mb.swap_count == 1);
    assert(mb.calls[0].image == 10u && mb.calls[0].clear == 1);
    assert(mb.calls[0].dst.x == 0 && mb.calls[0].dst.y == 0 && mb.calls[0].dst.w == 640 && mb.calls[0].dst.h == 480);
    assert(mb.calls[1].image == 20u && mb.calls[1].clear == 0);
    assert(mb.calls[1].dst.x == 0 && mb.calls[1].dst.y == 480 && mb.calls[1].dst.w == 640 && mb.calls[1].dst.h == 480);
    assert(out.metrics.last_draw_ns == 1000u);
    assert(out.metrics.last_swap_ns == 1000u);

    /* Trigger swap_failed latch */
    memset(&mb, 0, sizeof(mb));
    mb.fail_swap = 1;
    r = rgds_dobra_present(&out, 640, 960, 640, 480, &top, &bot, &backend, &mb);
    assert(r == RGDS_DOBRA_SWAP_FAILED);
    assert(out.swap_failed == 1);
    assert(out.submitted == 1u);

    /* Subsequent presents are blocked without calling backend */
    memset(&mb, 0, sizeof(mb));
    r = rgds_dobra_present(&out, 640, 960, 640, 480, &top, &bot, &backend, &mb);
    assert(r == RGDS_DOBRA_OUTPUT_BLOCKED);
    assert(mb.draw_count == 0);
    assert(mb.swap_count == 0);

    /* Recover output and present again */
    rgds_dobra_output_recover(&out);
    assert(out.swap_failed == 0);
    r = rgds_dobra_present(&out, 640, 960, 640, 480, &top, &bot, &backend, &mb);
    assert(r == RGDS_DOBRA_OK);
    assert(out.submitted == 2u);

    /* Negative controls: compose fail, invalid geometry */
    memset(&mb, 0, sizeof(mb));
    mb.fail_draw_on = 2;
    r = rgds_dobra_present(&out, 640, 960, 640, 480, &top, &bot, &backend, &mb);
    assert(r == RGDS_DOBRA_COMPOSE_FAILED);
    assert(out.swap_failed == 0);

    r = rgds_dobra_present(&out, 640, 480, 640, 480, &top, &bot, &backend, &mb);
    assert(r == RGDS_DOBRA_BAD_FRAME);
}

static void test_layout_switching_and_bottom_callbacks(void) {
    const rgds_dobra_backend_t backend = { .draw = mock_draw, .swap = mock_swap };
    const rgds_dobra_layer_t top = { .image = 100u, .aspect_w = 4, .aspect_h = 3, .linear = 1 };

    rgds_presentation_ctx_t ctx;
    assert(rgds_presentation_init(&ctx) == RGDS_OK);

    /* Game A bottom callback (e.g., OoT map/items) */
    game_bottom_state_t game_a = { .layer_image = 201u };
    assert(rgds_presentation_set_bottom_callback(
        &ctx, game_bottom_cb, &game_a, game_touch_cb, &game_a, 50000000ULL) == RGDS_OK);

    mock_backend_t mb = {0};
    rgds_dobra_result_t r = rgds_presentation_render_frame(
        &ctx, 1000000ULL, 640, 960, 640, 480, &top, &backend, &mb);
    assert(r == RGDS_DOBRA_OK);
    assert(game_a.calls == 1);
    assert(mb.draw_count == 2);
    assert(mb.calls[1].image == 201u);

    /* Within cadence interval, callback is not re-invoked, cached layer reused */
    memset(&mb, 0, sizeof(mb));
    r = rgds_presentation_render_frame(
        &ctx, 2000000ULL, 640, 960, 640, 480, &top, &backend, &mb);
    assert(r == RGDS_DOBRA_OK);
    assert(game_a.calls == 1);
    assert(mb.draw_count == 2);
    assert(mb.calls[1].image == 201u);

    /* Switch to side-by-side layout and Game B callback */
    game_bottom_state_t game_b = { .layer_image = 302u };
    assert(rgds_presentation_set_layout_mode(&ctx, RGDS_LAYOUT_SIDE_BY_SIDE) == RGDS_OK);
    assert(rgds_presentation_set_bottom_callback(
        &ctx, game_bottom_cb, &game_b, game_touch_cb, &game_b, 0u) == RGDS_OK);

    memset(&mb, 0, sizeof(mb));
    r = rgds_presentation_render_frame(
        &ctx, 3000000ULL, 1280, 480, 640, 480, &top, &backend, &mb);
    assert(r == RGDS_DOBRA_OK);
    assert(game_b.calls == 1);
    assert(mb.draw_count == 2);
    assert(mb.calls[0].dst.x == 0 && mb.calls[0].dst.w == 640);
    assert(mb.calls[1].image == 302u);
    assert(mb.calls[1].dst.x == 640 && mb.calls[1].dst.w == 640);

    /* Switch to top-only layout: bottom callback is not invoked */
    assert(rgds_presentation_set_layout_mode(&ctx, RGDS_LAYOUT_TOP_ONLY) == RGDS_OK);
    memset(&mb, 0, sizeof(mb));
    r = rgds_presentation_render_frame(
        &ctx, 4000000ULL, 640, 480, 640, 480, &top, &backend, &mb);
    assert(r == RGDS_DOBRA_OK);
    assert(game_b.calls == 1);
    assert(mb.draw_count == 1);

    rgds_presentation_shutdown(&ctx);
}

static void test_touchscreen_transforms(void) {
    rgds_dobra_rect_t r = { .x = 0, .y = 480, .w = 640, .h = 480 };
    int lx = -1, ly = -1;

    /* Rotation 0: center maps to (160, 120) */
    assert(rgds_dobra_touch_map(r, 320, 720, RGDS_PANEL_W, RGDS_PANEL_H, 0u, &lx, &ly) == 1);
    assert(lx == 160 && ly == 120);

    /* Rotation 90, 180, 270 */
    assert(rgds_dobra_touch_map(r, 0, 480, RGDS_PANEL_W, RGDS_PANEL_H, 90u, &lx, &ly) == 1);
    assert(lx == 0 && ly == 239);
    assert(rgds_dobra_touch_map(r, 0, 480, RGDS_PANEL_W, RGDS_PANEL_H, 180u, &lx, &ly) == 1);
    assert(lx == 319 && ly == 239);
    assert(rgds_dobra_touch_map(r, 0, 480, RGDS_PANEL_W, RGDS_PANEL_H, 270u, &lx, &ly) == 1);
    assert(lx == 319 && ly == 0);

    /* Out of bounds / top panel / invalid rotation rejected */
    assert(rgds_dobra_touch_map(r, 320, 479, RGDS_PANEL_W, RGDS_PANEL_H, 0u, &lx, &ly) == 0);
    assert(rgds_dobra_touch_map(r, 640, 720, RGDS_PANEL_W, RGDS_PANEL_H, 0u, &lx, &ly) == 0);
    assert(rgds_dobra_touch_map(r, 320, 720, RGDS_PANEL_W, RGDS_PANEL_H, 45u, &lx, &ly) == 0);

    /* Normalized sensor pixel mapping + NaN/out-of-range rejection */
    int px = 0, py = 0;
    assert(rgds_dobra_touch_pixel(r, 1.0, 1.0, &px, &py) == 1);
    assert(px == 639 && py == 959);
    assert(rgds_dobra_touch_pixel(r, -0.01, 0.5, &px, &py) == 0);
    assert(rgds_dobra_touch_pixel(r, 0.5, NAN, &px, &py) == 0);

    /* Stacked touch state + invalid display geometry rejection */
    rgds_touch_state_t ts;
    rgds_touch_reset(&ts);
    assert(rgds_touch_stacked(&ts, RGDS_TOUCH_DOWN, 1, 100, 100, 2, 4) == 0); /* invalid w/h */
    assert(rgds_touch_stacked(&ts, RGDS_TOUCH_DOWN, 1, 320, 100, 640, 960) == 0); /* top panel rejected */
    assert(rgds_touch_stacked(&ts, RGDS_TOUCH_DOWN, 1, 320, 720, 640, 960) == 1); /* bottom panel accepted */
    assert(ts.held == 1 && ts.x == 160 && ts.y == 120);
    assert(rgds_touch_stacked(&ts, RGDS_TOUCH_UP, 1, 320, 720, 640, 960) == 1);
    assert(ts.held == 0);
}

static void test_controls_analog_remap_hotkeys_and_rumble(void) {
    /* Built-in RG DS Plus GUID & camera filter */
    assert(rgds_physical_is_builtin(RGDS_BUILTIN_PAD_GUID) == 1);
    assert(rgds_physical_is_builtin(RGDS_BUILTIN_PAD_CRC_GUID) == 1);
    assert(rgds_physical_is_builtin("00000000000000000000000000000000") == 0);

    int8_t cx = 50, cy = -50;
    rgds_physical_filter_camera(1, &cx, &cy);
    assert(cx == 0 && cy == 0);

    /* Evdev physical codes */
    assert(rgds_evdev_to_pad_button(RGDS_EV_BTN_Z) == -1); /* F2 handled separately */
    assert(rgds_evdev_to_pad_button(RGDS_EV_BTN_START) == RGDS_PAD_BTN_START);
    assert(rgds_evdev_to_pad_button(RGDS_EV_BTN_MODE) == RGDS_PAD_BTN_GUIDE);

    /* Axial vs Radial deadzones */
    rgds_analog_config_t axial = { RGDS_DEADZONE_AXIAL, 20, 100, 80 };
    rgds_analog_config_t radial = { RGDS_DEADZONE_RADIAL, 20, 100, 80 };
    int8_t ox = 0, oy = 0;

    rgds_condition_stick(&axial, 5000, 32767, &ox, &oy);
    assert(ox == 0 && oy == 80);

    /* Diagonal inside radial deadzone (20% of 32767 ~= 6553): (4600, 4600) mag ~= 6505 <= 6553 */
    rgds_condition_stick(&radial, 4600, 4600, &ox, &oy);
    assert(ox == 0 && oy == 0);

    rgds_condition_stick(&radial, 20000, 20000, &ox, &oy);
    assert(ox > 0 && oy > 0 && ox <= 80 && oy <= 80);

    /* Presentation context: remapping, hotkeys (avoiding F+X/F+Y), tap latch, rumble */
    rgds_presentation_ctx_t ctx;
    assert(rgds_presentation_init(&ctx) == RGDS_OK);
    ctx.is_builtin_pad = 1;

    /* Unsupported rumble returns UNIMPLEMENTED */
    assert(rgds_presentation_trigger_rumble(&ctx, 1000, 2000, 100) == RGDS_ERR_UNIMPLEMENTED);
    rumble_log_t rlog = {0};
    assert(rgds_presentation_set_rumble(&ctx, mock_rumble, &rlog) == RGDS_OK);
    assert(rgds_presentation_trigger_rumble(&ctx, 1234, 5678, 250) == RGDS_OK);
    assert(rlog.count == 1 && rlog.low == 1234 && rlog.high == 5678 && rlog.ms == 250);

    /* Remap X -> C-UP */
    assert(rgds_input_remap_set(&ctx.remap, RGDS_PAD_BTN_X, RGDS_ACT_CUP) == RGDS_OK);
    assert(rgds_input_remap_set(&ctx.remap, 99u, RGDS_ACT_A) == RGDS_ERR_INVALID_ARG);

    /* Fast tap between ticks is latched */
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_X, 1) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_X, 0) == RGDS_OK);
    assert(rgds_presentation_feed_analogs(&ctx, 32767, 0, 12000, -12000) == RGDS_OK);

    rgds_pad_snapshot_t snap;
    assert(rgds_presentation_sample_pad(&ctx, &snap) == RGDS_OK);
    assert((snap.buttons & rgds_n64_action_mask(RGDS_ACT_CUP)) != 0u);
    assert(snap.stick_x == 80 && snap.stick_y == 0);
    assert(snap.cam_x == 0 && snap.cam_y == 0); /* builtin pad filters right stick */

    /* BananaOS hotkeys: F1 + X and F1 + Y must NOT trigger SETTINGS or QUIT */
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_GUIDE, 1) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_X, 1) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_X, 0) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_Y, 1) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_Y, 0) == RGDS_OK);
    assert(rgds_presentation_sample_pad(&ctx, &snap) == RGDS_OK);
    assert(snap.hotkeys == 0u);
    assert(snap.buttons == 0u); /* F1 blocks game input leakage */

    /* F1 + Start -> RGDS_HOTKEY_QUIT, out-of-order release does not leak Start */
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_START, 1) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_GUIDE, 0) == RGDS_OK);
    assert(rgds_presentation_sample_pad(&ctx, &snap) == RGDS_OK);
    assert(snap.hotkeys == RGDS_HOTKEY_QUIT);
    assert((snap.buttons & rgds_n64_action_mask(RGDS_ACT_START)) == 0u);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_START, 0) == RGDS_OK);

    /* F2 + Start -> RGDS_HOTKEY_SETTINGS */
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_START, 1) == RGDS_OK);
    assert(rgds_presentation_feed_f2(&ctx, 1) == RGDS_OK);
    assert(rgds_presentation_sample_pad(&ctx, &snap) == RGDS_OK);
    assert(snap.hotkeys == RGDS_HOTKEY_SETTINGS);
    assert(snap.buttons == 0u);
    assert(rgds_presentation_feed_f2(&ctx, 0) == RGDS_OK);
    assert(rgds_presentation_feed_button(&ctx, RGDS_PAD_BTN_START, 0) == RGDS_OK);

    rgds_presentation_shutdown(&ctx);
}

static void dummy_main(void* arg) {
    (void)arg;
}

static void test_runtime_subsystem_integration(void) {
    rgds_runtime_ctx_t* rt = rgds_runtime_create();
    assert(rt != NULL);

    rgds_presentation_ctx_t pres;
    assert(rgds_core_subsystem_register(rt) == RGDS_OK);
    assert(rgds_presentation_subsystem_register(rt, &pres) == RGDS_OK);

    const rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(rgds_game_descriptor_t),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_DUAL_SCREEN,
        .title_id = "TEST_P2_6",
        .title_name = "Test Presentation",
        .main_entry = dummy_main
    };

    assert(rgds_runtime_init(rt, &game) == RGDS_OK);
    const rgds_input_vtable_t* vt =
        (const rgds_input_vtable_t*)rgds_runtime_get_vtable(rt, RGDS_SUBSYS_INPUT);
    assert(vt != NULL && vt->poll != NULL && vt->read_touch != NULL);
    assert(vt->poll(&pres) == RGDS_OK);

    assert(rgds_presentation_feed_touch(
        &pres, RGDS_TOUCH_DOWN, 7, 160, 600, 640, 960, 0u) == RGDS_OK);
    int32_t tx = -1, ty = -1, pressed = 0;
    assert(vt->read_touch(&pres, &tx, &ty, &pressed) == RGDS_OK);
    assert(pressed == 1 && tx == 80 && ty == 60);

    assert(rgds_runtime_shutdown(rt) == RGDS_OK);
    rgds_runtime_destroy(rt);
}

int main(void) {
    test_dobra_present_and_swap_latch();
    test_layout_switching_and_bottom_callbacks();
    test_touchscreen_transforms();
    test_controls_analog_remap_hotkeys_and_rumble();
    test_runtime_subsystem_integration();
    printf("test_p2_6_presentation: PASS\n");
    return 0;
}
