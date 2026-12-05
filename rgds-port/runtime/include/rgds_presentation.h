#ifndef RGDS_PRESENTATION_H
#define RGDS_PRESENTATION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * Dual-Screen ("Dobra") Architecture Constants & Types
 * -------------------------------------------------------------------------- */

#define RGDS_PANEL_W 320
#define RGDS_PANEL_H 240
#define RGDS_PRESENTATION_MAX_BUTTONS 32u

typedef struct rgds_dobra_rect_s {
    int x;
    int y;
    int w;
    int h;
} rgds_dobra_rect_t;

typedef struct rgds_dobra_layer_s {
    uint32_t image;
    int aspect_w;
    int aspect_h;
    int linear;
} rgds_dobra_layer_t;

typedef enum rgds_dobra_result_e {
    RGDS_DOBRA_OK = 0,
    RGDS_DOBRA_BAD_FRAME = 1,
    RGDS_DOBRA_COMPOSE_FAILED = 2,
    RGDS_DOBRA_SWAP_FAILED = 3,
    RGDS_DOBRA_OUTPUT_BLOCKED = 4
} rgds_dobra_result_t;

typedef struct rgds_dobra_metrics_s {
    uint64_t results[RGDS_DOBRA_OUTPUT_BLOCKED + 1];
    uint64_t last_draw_ns;
    uint64_t last_swap_ns;
    uint64_t clock_errors;
} rgds_dobra_metrics_t;

typedef struct rgds_dobra_output_s {
    uint64_t submitted;
    int swap_failed;
    rgds_dobra_metrics_t metrics;
    uint64_t (*clock_ns)(void* user);
    void* clock_user;
} rgds_dobra_output_t;

typedef struct rgds_dobra_backend_s {
    int (*draw)(void* user, const rgds_dobra_layer_t* layer, rgds_dobra_rect_t dst, int clear);
    int (*swap)(void* user);
} rgds_dobra_backend_t;

typedef enum rgds_layout_mode_e {
    RGDS_LAYOUT_STACKED = 0,     /* Top above bottom (default handheld) */
    RGDS_LAYOUT_TOP_ONLY = 1,    /* Single top display */
    RGDS_LAYOUT_SIDE_BY_SIDE = 2 /* Top left, bottom right */
} rgds_layout_mode_t;

typedef struct rgds_dobra_layout_s {
    rgds_dobra_rect_t upper;
    rgds_dobra_rect_t lower;
    int has_lower;
} rgds_dobra_layout_t;

typedef struct rgds_dobra_panel_s {
    rgds_dobra_layer_t layer;
    uint64_t interval_ns;
    uint64_t next_ns;
    int valid;
    int dirty;
} rgds_dobra_panel_t;

typedef struct rgds_dobra_pacer_s {
    uint64_t period_ns;
    uint64_t next_ns;
    uint64_t missed;
    int started;
} rgds_dobra_pacer_t;

/* Core Dobra layout, presentation, panel cadence, and pacer API */
int rgds_dobra_layout(
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    rgds_dobra_layout_t* out);

int rgds_dobra_layout_with_mode(
    rgds_layout_mode_t mode,
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    rgds_dobra_layout_t* out);

rgds_dobra_result_t rgds_dobra_present(
    rgds_dobra_output_t* out,
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    const rgds_dobra_backend_t* backend,
    void* user);

rgds_dobra_result_t rgds_dobra_present_mode(
    rgds_dobra_output_t* out,
    rgds_layout_mode_t mode,
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    const rgds_dobra_backend_t* backend,
    void* user);

void rgds_dobra_output_recover(rgds_dobra_output_t* out);

int rgds_dobra_panel_due(const rgds_dobra_panel_t* panel, uint64_t now_ns);
int rgds_dobra_panel_publish(rgds_dobra_panel_t* panel, const rgds_dobra_layer_t* layer, uint64_t now_ns);
void rgds_dobra_panel_dirty(rgds_dobra_panel_t* panel);
void rgds_dobra_panel_clear(rgds_dobra_panel_t* panel);
const rgds_dobra_layer_t* rgds_dobra_panel_layer(const rgds_dobra_panel_t* panel);

int rgds_dobra_pacer_init(rgds_dobra_pacer_t* pacer, unsigned hz);
uint64_t rgds_dobra_pacer_wait_ns(const rgds_dobra_pacer_t* pacer, uint64_t now_ns);
int rgds_dobra_pacer_take(rgds_dobra_pacer_t* pacer, uint64_t now_ns);

/* --------------------------------------------------------------------------
 * Touchscreen Coordinate Transformation (320x240 Bottom-Screen Space)
 * -------------------------------------------------------------------------- */

typedef enum rgds_touch_event_e {
    RGDS_TOUCH_DOWN = 1,
    RGDS_TOUCH_MOVE = 2,
    RGDS_TOUCH_UP = 3
} rgds_touch_event_t;

typedef struct rgds_touch_state_s {
    int held;
    int queued;
    int64_t contact;
    int x;
    int y;
    int tap_x;
    int tap_y;
} rgds_touch_state_t;

int rgds_dobra_touch_map(
    rgds_dobra_rect_t rect,
    int x,
    int y,
    int logical_w,
    int logical_h,
    unsigned rotation,
    int* logical_x,
    int* logical_y);

int rgds_dobra_touch_pixel(
    rgds_dobra_rect_t sensor,
    double u,
    double v,
    int* x,
    int* y);

void rgds_touch_reset(rgds_touch_state_t* t);
int rgds_touch_bottom(rgds_touch_state_t* t, int event, int64_t contact, int x, int y);
int rgds_touch_stacked(
    rgds_touch_state_t* t,
    int event,
    int64_t contact,
    int x,
    int y,
    int w,
    int h);
int rgds_touch_stacked_rotated(
    rgds_touch_state_t* t,
    int event,
    int64_t contact,
    int x,
    int y,
    int w,
    int h,
    unsigned rotation);

/* --------------------------------------------------------------------------
 * Physical RG DS Plus Controls, Deadzones, Remapping & Hotkeys
 * -------------------------------------------------------------------------- */

#define RGDS_BUILTIN_PAD_GUID "190000004b4800000111000000010000"
#define RGDS_BUILTIN_PAD_CRC_GUID "19009b4d4b4800000111000000010000"
#define RGDS_BUILTIN_PAD_BINDINGS \
    ",retrogame_joypad,a:b1,b:b0,back:b8,guide:b10,dpdown:b14,dpleft:b15,dpright:b16,dpup:b13,leftshoulder:b4,leftstick:b11,lefttrigger:b6,leftx:a0,lefty:a1,rightshoulder:b5,rightstick:b12,righttrigger:b7,start:b9,x:b2,y:b3,platform:Linux,"
#define RGDS_BUILTIN_PAD_MAPPING RGDS_BUILTIN_PAD_GUID RGDS_BUILTIN_PAD_BINDINGS
#define RGDS_BUILTIN_PAD_CRC_MAPPING RGDS_BUILTIN_PAD_CRC_GUID RGDS_BUILTIN_PAD_BINDINGS

/* Linux evdev physical codes validated on RG DS Plus */
enum rgds_evdev_code_e {
    RGDS_EV_BTN_A = 304,
    RGDS_EV_BTN_B = 305,
    RGDS_EV_BTN_C = 306,
    RGDS_EV_BTN_X = 307,
    RGDS_EV_BTN_Y = 308,
    RGDS_EV_BTN_Z = 309, /* F2 physical button */
    RGDS_EV_BTN_TL = 310,
    RGDS_EV_BTN_TR = 311,
    RGDS_EV_BTN_TL2 = 312,
    RGDS_EV_BTN_TR2 = 313,
    RGDS_EV_BTN_SELECT = 314,
    RGDS_EV_BTN_START = 315,
    RGDS_EV_BTN_MODE = 316, /* F1 / Guide physical button */
    RGDS_EV_BTN_THUMBL = 317,
    RGDS_EV_BTN_THUMBR = 318
};

/* SDL/normalized button indices (0..31) matching RGDS_BUILTIN_PAD_BINDINGS */
enum rgds_pad_button_e {
    RGDS_PAD_BTN_B = 0,
    RGDS_PAD_BTN_A = 1,
    RGDS_PAD_BTN_X = 2,
    RGDS_PAD_BTN_Y = 3,
    RGDS_PAD_BTN_L = 4,
    RGDS_PAD_BTN_R = 5,
    RGDS_PAD_BTN_L2 = 6,
    RGDS_PAD_BTN_R2 = 7,
    RGDS_PAD_BTN_SELECT = 8,
    RGDS_PAD_BTN_START = 9,
    RGDS_PAD_BTN_GUIDE = 10, /* F1 */
    RGDS_PAD_BTN_L3 = 11,
    RGDS_PAD_BTN_R3 = 12,
    RGDS_PAD_BTN_DPAD_UP = 13,
    RGDS_PAD_BTN_DPAD_DOWN = 14,
    RGDS_PAD_BTN_DPAD_LEFT = 15,
    RGDS_PAD_BTN_DPAD_RIGHT = 16
};

/* N64 physical tap latch */
#define RGDS_PHYSICAL_A 0x8000u
#define RGDS_PHYSICAL_B 0x4000u
#define RGDS_PHYSICAL_START 0x1000u
#define RGDS_PHYSICAL_CBUTTONS 0x000Fu
#define RGDS_PHYSICAL_LATCH_MASK \
    (RGDS_PHYSICAL_A | RGDS_PHYSICAL_B | RGDS_PHYSICAL_START | RGDS_PHYSICAL_CBUTTONS)

typedef struct rgds_physical_latch_s {
    int32_t instance;
    uint16_t pending;
    int active;
} rgds_physical_latch_t;

int rgds_physical_is_builtin(const char* guid);
void rgds_physical_filter_camera(int builtin, int8_t* x, int8_t* y);
int rgds_evdev_to_pad_button(uint16_t evdev_code);

void rgds_physical_latch_reset(rgds_physical_latch_t* s);
void rgds_physical_latch_bind(rgds_physical_latch_t* s, int active, int32_t instance);
void rgds_physical_latch_down(rgds_physical_latch_t* s, int32_t instance, uint16_t action);
uint16_t rgds_physical_latch_commit(rgds_physical_latch_t* s, uint16_t held);

/* Remappable N64 target actions */
typedef enum rgds_n64_action_e {
    RGDS_ACT_NONE = 0,
    RGDS_ACT_A,
    RGDS_ACT_B,
    RGDS_ACT_Z,
    RGDS_ACT_L,
    RGDS_ACT_R,
    RGDS_ACT_CUP,
    RGDS_ACT_CDOWN,
    RGDS_ACT_CLEFT,
    RGDS_ACT_CRIGHT,
    RGDS_ACT_START,
    RGDS_ACT_DUP,
    RGDS_ACT_DDOWN,
    RGDS_ACT_DLEFT,
    RGDS_ACT_DRIGHT,
    RGDS_ACT_COUNT
} rgds_n64_action_t;

uint16_t rgds_n64_action_mask(int action);
const char* rgds_n64_action_name(int action);

typedef enum rgds_deadzone_mode_e {
    RGDS_DEADZONE_AXIAL = 0,
    RGDS_DEADZONE_RADIAL = 1
} rgds_deadzone_mode_t;

typedef struct rgds_analog_config_s {
    rgds_deadzone_mode_t mode;
    int deadzone_pct;    /* 0..40% */
    int sensitivity_pct; /* 50..150% */
    int max_out;         /* e.g. 80 or 127 */
} rgds_analog_config_t;

int8_t rgds_condition_axis(int raw, int max_out, int deadzone_pct, int sensitivity_pct);
void rgds_condition_stick(
    const rgds_analog_config_t* cfg,
    int raw_x,
    int raw_y,
    int8_t* out_x,
    int8_t* out_y);

/* BananaOS-compatible hotkeys (avoids F+X for menu and F+Y for FPS) */
enum rgds_hotkey_flag_e {
    RGDS_HOTKEY_SETTINGS = 1,
    RGDS_HOTKEY_QUIT = 2
};

typedef struct rgds_banana_hotkeys_s {
    uint32_t down;
    uint32_t blocked;
    unsigned pending;
    int f1;
    int f2;
} rgds_banana_hotkeys_t;

void rgds_hotkeys_reset(rgds_banana_hotkeys_t* s);
void rgds_hotkeys_event(
    rgds_banana_hotkeys_t* s,
    unsigned button,
    int down,
    unsigned f1,
    unsigned start);
void rgds_hotkeys_f2_event(
    rgds_banana_hotkeys_t* s,
    int down,
    unsigned start,
    int start_down);
int rgds_hotkeys_blocks(const rgds_banana_hotkeys_t* s, unsigned button);
unsigned rgds_hotkeys_take(rgds_banana_hotkeys_t* s);

typedef struct rgds_input_remap_s {
    uint8_t button_to_action[RGDS_PRESENTATION_MAX_BUTTONS];
} rgds_input_remap_t;

void rgds_input_remap_init_default(rgds_input_remap_t* remap);
rgds_status_t rgds_input_remap_set(
    rgds_input_remap_t* remap,
    unsigned physical_button,
    rgds_n64_action_t action);
uint16_t rgds_input_remap_apply(
    const rgds_input_remap_t* remap,
    const rgds_banana_hotkeys_t* hotkeys,
    uint32_t physical_buttons_mask);

/* --------------------------------------------------------------------------
 * Presentation Context & Per-Game Bottom-Screen Content Callback
 * -------------------------------------------------------------------------- */

typedef rgds_status_t (*rgds_bottom_content_fn)(
    void* user_ctx,
    uint64_t now_ns,
    rgds_dobra_layer_t* out_layer,
    int* out_updated);

typedef void (*rgds_bottom_touch_fn)(
    void* user_ctx,
    int event,
    int panel_x,
    int panel_y);

typedef void (*rgds_rumble_fn)(
    void* user_ctx,
    uint16_t low_freq,
    uint16_t high_freq,
    uint32_t duration_ms);

typedef rgds_status_t (*rgds_input_poll_fn)(void* user_ctx);

typedef struct rgds_pad_snapshot_s {
    uint16_t buttons;
    int8_t stick_x;
    int8_t stick_y;
    int8_t cam_x;
    int8_t cam_y;
    unsigned hotkeys;
} rgds_pad_snapshot_t;

typedef struct rgds_presentation_ctx_s {
    rgds_dobra_output_t output;
    rgds_dobra_panel_t bottom_panel;
    rgds_dobra_pacer_t pacer;
    rgds_layout_mode_t layout_mode;

    rgds_touch_state_t touch;
    rgds_physical_latch_t latch;
    rgds_banana_hotkeys_t hotkeys;
    rgds_input_remap_t remap;

    rgds_analog_config_t left_analog;
    rgds_analog_config_t right_analog;
    int is_builtin_pad;

    uint32_t raw_buttons;
    int raw_lx;
    int raw_ly;
    int raw_rx;
    int raw_ry;

    rgds_bottom_content_fn bottom_content;
    void* bottom_content_ctx;
    rgds_bottom_touch_fn bottom_touch;
    void* bottom_touch_ctx;

    rgds_rumble_fn rumble_cb;
    void* rumble_ctx;

    rgds_input_poll_fn external_poll;
    void* external_poll_ctx;

    int initialized;
} rgds_presentation_ctx_t;

rgds_status_t rgds_presentation_init(rgds_presentation_ctx_t* ctx);
void rgds_presentation_shutdown(rgds_presentation_ctx_t* ctx);

rgds_status_t rgds_presentation_set_layout_mode(
    rgds_presentation_ctx_t* ctx,
    rgds_layout_mode_t mode);

rgds_status_t rgds_presentation_set_bottom_callback(
    rgds_presentation_ctx_t* ctx,
    rgds_bottom_content_fn content_fn,
    void* content_ctx,
    rgds_bottom_touch_fn touch_fn,
    void* touch_ctx,
    uint64_t interval_ns);

rgds_status_t rgds_presentation_set_rumble(
    rgds_presentation_ctx_t* ctx,
    rgds_rumble_fn rumble_fn,
    void* rumble_ctx);

rgds_status_t rgds_presentation_trigger_rumble(
    rgds_presentation_ctx_t* ctx,
    uint16_t low_freq,
    uint16_t high_freq,
    uint32_t duration_ms);

rgds_status_t rgds_presentation_set_external_poll(
    rgds_presentation_ctx_t* ctx,
    rgds_input_poll_fn poll_fn,
    void* poll_ctx);

rgds_status_t rgds_presentation_feed_button(
    rgds_presentation_ctx_t* ctx,
    unsigned button,
    int down);

rgds_status_t rgds_presentation_feed_f2(
    rgds_presentation_ctx_t* ctx,
    int down);

rgds_status_t rgds_presentation_feed_analogs(
    rgds_presentation_ctx_t* ctx,
    int lx,
    int ly,
    int rx,
    int ry);

rgds_status_t rgds_presentation_feed_touch(
    rgds_presentation_ctx_t* ctx,
    int event,
    int64_t contact,
    int x,
    int y,
    int drawable_w,
    int drawable_h,
    unsigned rotation);

rgds_status_t rgds_presentation_sample_pad(
    rgds_presentation_ctx_t* ctx,
    rgds_pad_snapshot_t* out_pad);

rgds_dobra_result_t rgds_presentation_render_frame(
    rgds_presentation_ctx_t* ctx,
    uint64_t now_ns,
    int drawable_w,
    int drawable_h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* top_layer,
    const rgds_dobra_backend_t* backend,
    void* backend_user);

/* Runtime subsystem registration for RGDS_SUBSYS_INPUT */
rgds_status_t rgds_presentation_subsystem_register(
    rgds_runtime_ctx_t* runtime,
    rgds_presentation_ctx_t* pres_ctx);

const rgds_subsystem_desc_t* rgds_presentation_subsystem_descriptor(
    rgds_presentation_ctx_t* pres_ctx);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_PRESENTATION_H */
