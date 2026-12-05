#include "rgds_presentation.h"

#include <limits.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Internal Helpers
 * -------------------------------------------------------------------------- */

static int layer_valid(const rgds_dobra_layer_t* l) {
    return l != NULL &&
           l->image != 0u &&
           l->aspect_w > 0 &&
           l->aspect_h > 0 &&
           (l->linear == 0 || l->linear == 1);
}

static int fit_layer(const rgds_dobra_layer_t* l, rgds_dobra_rect_t r, rgds_dobra_rect_t* out) {
    if (!layer_valid(l) || out == NULL || r.w <= 0 || r.h <= 0) {
        return 0;
    }
    int w = r.w;
    int h = r.h;
    if ((int64_t)w * l->aspect_h > (int64_t)h * l->aspect_w) {
        w = (int)((int64_t)h * l->aspect_w / l->aspect_h);
    } else {
        h = (int)((int64_t)w * l->aspect_h / l->aspect_w);
    }
    if (w <= 0 || h <= 0) {
        return 0;
    }
    out->x = r.x + (r.w - w) / 2;
    out->y = r.y + (r.h - h) / 2;
    out->w = w;
    out->h = h;
    return 1;
}

static uint64_t add_sat(uint64_t a, uint64_t b) {
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

static int rect_valid(rgds_dobra_rect_t r) {
    return r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 &&
           r.x <= INT_MAX - r.w && r.y <= INT_MAX - r.h;
}

static int scale_coord(int v, int span, int size) {
    return (int)((int64_t)v * size / span);
}

static uint64_t isqrt64(uint64_t n) {
    uint64_t x = n;
    uint64_t y = (x + 1u) / 2u;
    if (n == 0u) {
        return 0u;
    }
    while (y < x) {
        x = y;
        y = (x + n / x) / 2u;
    }
    return x;
}

/* --------------------------------------------------------------------------
 * Dobra Layout, Presentation, Panel Cadence & Pacer
 * -------------------------------------------------------------------------- */

int rgds_dobra_layout_with_mode(
    rgds_layout_mode_t mode,
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    rgds_dobra_layout_t* out) {
    if (out == NULL || w <= 0 || h <= 0 || top_w <= 0 || top_h <= 0) {
        return 0;
    }

    rgds_dobra_layout_t l;
    memset(&l, 0, sizeof(l));

    switch (mode) {
    case RGDS_LAYOUT_STACKED:
        if (top_w > w || top_h >= h) {
            return 0;
        }
        if (!fit_layer(upper, (rgds_dobra_rect_t){0, 0, top_w, top_h}, &l.upper)) {
            return 0;
        }
        if (lower != NULL) {
            if (!fit_layer(lower, (rgds_dobra_rect_t){0, top_h, w, h - top_h}, &l.lower)) {
                return 0;
            }
            l.has_lower = 1;
        }
        break;

    case RGDS_LAYOUT_TOP_ONLY:
        if (top_w > w || top_h > h) {
            return 0;
        }
        if (!fit_layer(upper, (rgds_dobra_rect_t){0, 0, top_w, top_h}, &l.upper)) {
            return 0;
        }
        l.has_lower = 0;
        break;

    case RGDS_LAYOUT_SIDE_BY_SIDE:
        if (top_w >= w || top_h > h) {
            return 0;
        }
        if (!fit_layer(upper, (rgds_dobra_rect_t){0, 0, top_w, top_h}, &l.upper)) {
            return 0;
        }
        if (lower != NULL) {
            if (!fit_layer(lower, (rgds_dobra_rect_t){top_w, 0, w - top_w, h}, &l.lower)) {
                return 0;
            }
            l.has_lower = 1;
        }
        break;

    default:
        return 0;
    }

    *out = l;
    return 1;
}

int rgds_dobra_layout(
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    rgds_dobra_layout_t* out) {
    return rgds_dobra_layout_with_mode(
        RGDS_LAYOUT_STACKED, w, h, top_w, top_h, upper, lower, out);
}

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
    void* user) {
    if (out == NULL) {
        return RGDS_DOBRA_BAD_FRAME;
    }
    if (out->swap_failed) {
        out->metrics.results[RGDS_DOBRA_OUTPUT_BLOCKED]++;
        return RGDS_DOBRA_OUTPUT_BLOCKED;
    }
    if (backend == NULL || backend->draw == NULL || backend->swap == NULL) {
        out->metrics.results[RGDS_DOBRA_BAD_FRAME]++;
        return RGDS_DOBRA_BAD_FRAME;
    }

    rgds_dobra_layout_t layout;
    if (!rgds_dobra_layout_with_mode(mode, w, h, top_w, top_h, upper, lower, &layout)) {
        out->metrics.results[RGDS_DOBRA_BAD_FRAME]++;
        return RGDS_DOBRA_BAD_FRAME;
    }

    uint64_t t0 = 0u;
    uint64_t t1 = 0u;
    if (out->clock_ns != NULL) {
        t0 = out->clock_ns(out->clock_user);
    }

    if (!backend->draw(user, upper, layout.upper, 1)) {
        out->metrics.results[RGDS_DOBRA_COMPOSE_FAILED]++;
        return RGDS_DOBRA_COMPOSE_FAILED;
    }
    if (layout.has_lower && !backend->draw(user, lower, layout.lower, 0)) {
        out->metrics.results[RGDS_DOBRA_COMPOSE_FAILED]++;
        return RGDS_DOBRA_COMPOSE_FAILED;
    }

    if (out->clock_ns != NULL) {
        t1 = out->clock_ns(out->clock_user);
        if (t1 >= t0) {
            out->metrics.last_draw_ns = t1 - t0;
        } else {
            out->metrics.clock_errors++;
        }
        t0 = t1;
    }

    if (!backend->swap(user)) {
        out->swap_failed = 1;
        out->metrics.results[RGDS_DOBRA_SWAP_FAILED]++;
        return RGDS_DOBRA_SWAP_FAILED;
    }

    if (out->clock_ns != NULL) {
        t1 = out->clock_ns(out->clock_user);
        if (t1 >= t0) {
            out->metrics.last_swap_ns = t1 - t0;
        } else {
            out->metrics.clock_errors++;
        }
    }

    out->submitted++;
    out->metrics.results[RGDS_DOBRA_OK]++;
    return RGDS_DOBRA_OK;
}

rgds_dobra_result_t rgds_dobra_present(
    rgds_dobra_output_t* out,
    int w,
    int h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* upper,
    const rgds_dobra_layer_t* lower,
    const rgds_dobra_backend_t* backend,
    void* user) {
    return rgds_dobra_present_mode(
        out, RGDS_LAYOUT_STACKED, w, h, top_w, top_h, upper, lower, backend, user);
}

void rgds_dobra_output_recover(rgds_dobra_output_t* out) {
    if (out != NULL) {
        out->swap_failed = 0;
    }
}

int rgds_dobra_panel_due(const rgds_dobra_panel_t* p, uint64_t now_ns) {
    return p != NULL && (!p->valid || p->dirty || (p->interval_ns != 0u && now_ns >= p->next_ns));
}

int rgds_dobra_panel_publish(
    rgds_dobra_panel_t* p,
    const rgds_dobra_layer_t* l,
    uint64_t now_ns) {
    if (p == NULL || !layer_valid(l)) {
        return 0;
    }
    uint64_t wait = p->interval_ns;
    if (p->valid && wait != 0u && now_ns >= p->next_ns) {
        wait -= (now_ns - p->next_ns) % wait;
    }
    p->layer = *l;
    p->valid = 1;
    p->dirty = 0;
    p->next_ns = add_sat(now_ns, wait);
    return 1;
}

void rgds_dobra_panel_dirty(rgds_dobra_panel_t* p) {
    if (p != NULL) {
        p->dirty = 1;
    }
}

void rgds_dobra_panel_clear(rgds_dobra_panel_t* p) {
    if (p != NULL) {
        p->valid = 0;
        p->dirty = 1;
        memset(&p->layer, 0, sizeof(p->layer));
    }
}

const rgds_dobra_layer_t* rgds_dobra_panel_layer(const rgds_dobra_panel_t* p) {
    return (p != NULL && p->valid) ? &p->layer : NULL;
}

int rgds_dobra_pacer_init(rgds_dobra_pacer_t* p, unsigned hz) {
    if (p == NULL || hz < 1u || hz > 1000u) {
        return 0;
    }
    memset(p, 0, sizeof(*p));
    p->period_ns = (UINT64_C(1000000000) + hz / 2u) / hz;
    return 1;
}

uint64_t rgds_dobra_pacer_wait_ns(const rgds_dobra_pacer_t* p, uint64_t now_ns) {
    return (p != NULL && p->started && p->next_ns > now_ns) ? (p->next_ns - now_ns) : 0u;
}

int rgds_dobra_pacer_take(rgds_dobra_pacer_t* p, uint64_t now_ns) {
    if (p == NULL || p->period_ns == 0u || rgds_dobra_pacer_wait_ns(p, now_ns) != 0u) {
        return 0;
    }
    if (!p->started) {
        p->started = 1;
        p->next_ns = add_sat(now_ns, p->period_ns);
    } else {
        uint64_t elapsed = now_ns - p->next_ns;
        uint64_t missed = elapsed / p->period_ns;
        p->missed = add_sat(p->missed, missed);
        p->next_ns = add_sat(now_ns, p->period_ns - (elapsed % p->period_ns));
    }
    return 1;
}

/* --------------------------------------------------------------------------
 * Touchscreen Transformation
 * -------------------------------------------------------------------------- */

int rgds_dobra_touch_map(
    rgds_dobra_rect_t r,
    int x,
    int y,
    int lw,
    int lh,
    unsigned rotation,
    int* lx,
    int* ly) {
    if (lx == NULL || ly == NULL || lw <= 0 || lh <= 0 || !rect_valid(r) ||
        x < r.x || y < r.y || x >= r.x + r.w || y >= r.y + r.h) {
        return 0;
    }
    x -= r.x;
    y -= r.y;
    int a = 0;
    int b = 0;
    switch (rotation) {
    case 0:
        a = scale_coord(x, r.w, lw);
        b = scale_coord(y, r.h, lh);
        break;
    case 90:
        a = scale_coord(y, r.h, lw);
        b = lh - 1 - scale_coord(x, r.w, lh);
        break;
    case 180:
        a = lw - 1 - scale_coord(x, r.w, lw);
        b = lh - 1 - scale_coord(y, r.h, lh);
        break;
    case 270:
        a = lw - 1 - scale_coord(y, r.h, lw);
        b = scale_coord(x, r.w, lh);
        break;
    default:
        return 0;
    }
    *lx = a;
    *ly = b;
    return 1;
}

int rgds_dobra_touch_pixel(
    rgds_dobra_rect_t r,
    double u,
    double v,
    int* x,
    int* y) {
    if (x == NULL || y == NULL || !rect_valid(r) ||
        !(u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0)) {
        return 0;
    }
    int a = (int)(u * r.w);
    int b = (int)(v * r.h);
    *x = r.x + (a < r.w ? a : r.w - 1);
    *y = r.y + (b < r.h ? b : r.h - 1);
    return 1;
}

void rgds_touch_reset(rgds_touch_state_t* t) {
    if (t != NULL) {
        memset(t, 0, sizeof(*t));
        t->contact = -1;
    }
}

int rgds_touch_bottom(rgds_touch_state_t* t, int event, int64_t contact, int x, int y) {
    if (t == NULL) {
        return 0;
    }
    int inside = (x >= 0 && x < RGDS_PANEL_W && y >= 0 && y < RGDS_PANEL_H);
    if (event == RGDS_TOUCH_DOWN) {
        if (!inside || t->held || t->queued) {
            return 0;
        }
        t->held = 1;
        t->queued = 1;
        t->contact = contact;
        t->x = x;
        t->tap_x = x;
        t->y = y;
        t->tap_y = y;
        return 1;
    }
    if (!t->held || t->contact != contact) {
        return 0;
    }
    if (event == RGDS_TOUCH_UP) {
        t->held = 0;
        t->contact = -1;
        return 1;
    }
    if (event == RGDS_TOUCH_MOVE) {
        t->x = inside ? x : -1;
        t->y = inside ? y : -1;
        return 1;
    }
    return 0;
}

int rgds_touch_stacked_rotated(
    rgds_touch_state_t* t,
    int event,
    int64_t contact,
    int x,
    int y,
    int w,
    int h,
    unsigned rotation) {
    if (t == NULL || w < 4 || h < 8 || w > 16384 || h > 16384) {
        return 0;
    }
    rgds_dobra_layout_t layout;
    const rgds_dobra_layer_t image = {1u, RGDS_PANEL_W, RGDS_PANEL_H, 0};
    int lx = -1;
    int ly = -1;
    if (!rgds_dobra_layout(w, h, w, h / 2, &image, &image, &layout) ||
        !rgds_dobra_touch_map(layout.lower, x, y, RGDS_PANEL_W, RGDS_PANEL_H, rotation, &lx, &ly)) {
        return rgds_touch_bottom(t, event, contact, -1, -1);
    }
    return rgds_touch_bottom(t, event, contact, lx, ly);
}

int rgds_touch_stacked(
    rgds_touch_state_t* t,
    int event,
    int64_t contact,
    int x,
    int y,
    int w,
    int h) {
    return rgds_touch_stacked_rotated(t, event, contact, x, y, w, h, 0u);
}

/* --------------------------------------------------------------------------
 * Physical Input, Deadzones, Remapping & BananaOS Hotkeys
 * -------------------------------------------------------------------------- */

int rgds_physical_is_builtin(const char* guid) {
    return guid != NULL &&
           (strcmp(guid, RGDS_BUILTIN_PAD_GUID) == 0 ||
            strcmp(guid, RGDS_BUILTIN_PAD_CRC_GUID) == 0);
}

void rgds_physical_filter_camera(int builtin, int8_t* x, int8_t* y) {
    if (builtin) {
        if (x != NULL) {
            *x = 0;
        }
        if (y != NULL) {
            *y = 0;
        }
    }
}

int rgds_evdev_to_pad_button(uint16_t evdev_code) {
    switch (evdev_code) {
    case RGDS_EV_BTN_A:
        return RGDS_PAD_BTN_B;
    case RGDS_EV_BTN_B:
        return RGDS_PAD_BTN_A;
    case RGDS_EV_BTN_X:
        return RGDS_PAD_BTN_X;
    case RGDS_EV_BTN_Y:
        return RGDS_PAD_BTN_Y;
    case RGDS_EV_BTN_TL:
        return RGDS_PAD_BTN_L;
    case RGDS_EV_BTN_TR:
        return RGDS_PAD_BTN_R;
    case RGDS_EV_BTN_TL2:
        return RGDS_PAD_BTN_L2;
    case RGDS_EV_BTN_TR2:
        return RGDS_PAD_BTN_R2;
    case RGDS_EV_BTN_SELECT:
        return RGDS_PAD_BTN_SELECT;
    case RGDS_EV_BTN_START:
        return RGDS_PAD_BTN_START;
    case RGDS_EV_BTN_MODE:
        return RGDS_PAD_BTN_GUIDE;
    case RGDS_EV_BTN_THUMBL:
        return RGDS_PAD_BTN_L3;
    case RGDS_EV_BTN_THUMBR:
        return RGDS_PAD_BTN_R3;
    default:
        return -1;
    }
}

void rgds_physical_latch_reset(rgds_physical_latch_t* s) {
    if (s != NULL) {
        s->pending = 0u;
    }
}

void rgds_physical_latch_bind(rgds_physical_latch_t* s, int active, int32_t instance) {
    if (s == NULL) {
        return;
    }
    if (!active || !s->active || instance != s->instance) {
        s->pending = 0u;
    }
    s->active = active;
    s->instance = instance;
}

void rgds_physical_latch_down(rgds_physical_latch_t* s, int32_t instance, uint16_t action) {
    if (s != NULL && s->active && s->instance == instance) {
        s->pending |= (uint16_t)(action & RGDS_PHYSICAL_LATCH_MASK);
    }
}

uint16_t rgds_physical_latch_commit(rgds_physical_latch_t* s, uint16_t held) {
    if (s == NULL) {
        return held;
    }
    uint16_t out = (uint16_t)(held | (s->active ? s->pending : 0u));
    s->pending = 0u;
    return out;
}

uint16_t rgds_n64_action_mask(int action) {
    static const uint16_t masks[RGDS_ACT_COUNT] = {
        0x0000u, /* NONE */
        0x8000u, /* A */
        0x4000u, /* B */
        0x2000u, /* Z */
        0x0020u, /* L */
        0x0010u, /* R */
        0x0008u, /* C-UP */
        0x0004u, /* C-DOWN */
        0x0002u, /* C-LEFT */
        0x0001u, /* C-RIGHT */
        0x1000u, /* START */
        0x0800u, /* D-UP */
        0x0400u, /* D-DOWN */
        0x0200u, /* D-LEFT */
        0x0100u  /* D-RIGHT */
    };
    return (action >= 0 && action < RGDS_ACT_COUNT) ? masks[action] : 0u;
}

const char* rgds_n64_action_name(int action) {
    static const char* const names[RGDS_ACT_COUNT] = {
        "NONE", "A", "B", "Z", "L", "R",
        "C-UP", "C-DOWN", "C-LEFT", "C-RIGHT", "START",
        "D-UP", "D-DOWN", "D-LEFT", "D-RIGHT"
    };
    return (action >= 0 && action < RGDS_ACT_COUNT) ? names[action] : "NONE";
}

int8_t rgds_condition_axis(int raw, int max_out, int deadzone_pct, int sensitivity_pct) {
    if (max_out <= 0) {
        return 0;
    }
    if (max_out > 127) {
        max_out = 127;
    }
    if (deadzone_pct < 0) {
        deadzone_pct = 0;
    }
    if (deadzone_pct > 40) {
        deadzone_pct = 40;
    }
    if (sensitivity_pct < 50) {
        sensitivity_pct = 50;
    }
    if (sensitivity_pct > 150) {
        sensitivity_pct = 150;
    }

    int dz = (deadzone_pct * 32767) / 100;
    int64_t abs_raw = raw < 0 ? -(int64_t)raw : (int64_t)raw;
    if (abs_raw <= dz) {
        return 0;
    }
    int denom = 32767 - dz;
    if (denom <= 0) {
        return 0;
    }
    int64_t scaled = (abs_raw - dz) * max_out * sensitivity_pct / ((int64_t)denom * 100);
    if (scaled > max_out) {
        scaled = max_out;
    }
    return (int8_t)(raw < 0 ? -scaled : scaled);
}

void rgds_condition_stick(
    const rgds_analog_config_t* cfg,
    int raw_x,
    int raw_y,
    int8_t* out_x,
    int8_t* out_y) {
    if (out_x == NULL || out_y == NULL) {
        return;
    }
    if (cfg == NULL) {
        *out_x = 0;
        *out_y = 0;
        return;
    }
    int max_out = cfg->max_out > 0 ? (cfg->max_out > 127 ? 127 : cfg->max_out) : 80;
    int dz_pct = cfg->deadzone_pct < 0 ? 0 : (cfg->deadzone_pct > 40 ? 40 : cfg->deadzone_pct);
    int sens_pct = cfg->sensitivity_pct < 50 ? 50 : (cfg->sensitivity_pct > 150 ? 150 : cfg->sensitivity_pct);

    if (cfg->mode == RGDS_DEADZONE_AXIAL) {
        *out_x = rgds_condition_axis(raw_x, max_out, dz_pct, sens_pct);
        *out_y = rgds_condition_axis(raw_y, max_out, dz_pct, sens_pct);
        return;
    }

    int64_t rx = raw_x;
    int64_t ry = raw_y;
    uint64_t mag_sq = (uint64_t)(rx * rx + ry * ry);
    uint64_t mag = isqrt64(mag_sq);
    int64_t dz = (int64_t)(dz_pct * 32767) / 100;
    if ((int64_t)mag <= dz || mag == 0u) {
        *out_x = 0;
        *out_y = 0;
        return;
    }

    int64_t denom = 32767 - dz;
    if (denom <= 0) {
        *out_x = 0;
        *out_y = 0;
        return;
    }

    int64_t scaled_mag = ((int64_t)mag - dz) * max_out * sens_pct / (denom * 100);
    if (scaled_mag > max_out) {
        scaled_mag = max_out;
    }

    int64_t sx = (rx * scaled_mag) / (int64_t)mag;
    int64_t sy = (ry * scaled_mag) / (int64_t)mag;
    if (sx > max_out) sx = max_out;
    if (sx < -max_out) sx = -max_out;
    if (sy > max_out) sy = max_out;
    if (sy < -max_out) sy = -max_out;
    *out_x = (int8_t)sx;
    *out_y = (int8_t)sy;
}

void rgds_hotkeys_reset(rgds_banana_hotkeys_t* s) {
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

void rgds_hotkeys_event(
    rgds_banana_hotkeys_t* s,
    unsigned button,
    int down,
    unsigned f1,
    unsigned start) {
    if (s == NULL || button >= RGDS_PRESENTATION_MAX_BUTTONS) {
        return;
    }
    uint32_t bit = UINT32_C(1) << button;
    int was = (s->down & bit) != 0u;
    if (!down) {
        s->down &= ~bit;
        s->blocked &= ~bit;
        if (button == f1) {
            s->f1 = 0;
        }
        return;
    }
    s->down |= bit;
    if (button == f1) {
        s->f1 = 1;
        s->blocked |= s->down & ~bit;
        return;
    }
    if (s->f1) {
        s->blocked |= bit;
        if (!was && button == start) {
            s->pending |= RGDS_HOTKEY_QUIT;
        }
    }
}

void rgds_hotkeys_f2_event(
    rgds_banana_hotkeys_t* s,
    int down,
    unsigned start,
    int start_down) {
    if (s == NULL) {
        return;
    }
    s->f2 = down ? 1 : 0;
    if (down) {
        if (start_down && start < RGDS_PRESENTATION_MAX_BUTTONS) {
            s->blocked |= UINT32_C(1) << start;
        }
        if (start_down) {
            s->pending |= RGDS_HOTKEY_SETTINGS;
        }
    } else if (!start_down && start < RGDS_PRESENTATION_MAX_BUTTONS) {
        s->blocked &= ~(UINT32_C(1) << start);
    }
}

int rgds_hotkeys_blocks(const rgds_banana_hotkeys_t* s, unsigned button) {
    if (s == NULL) {
        return 0;
    }
    return s->f1 || s->f2 ||
           (button < RGDS_PRESENTATION_MAX_BUTTONS &&
            (s->blocked & (UINT32_C(1) << button)) != 0u);
}

unsigned rgds_hotkeys_take(rgds_banana_hotkeys_t* s) {
    if (s == NULL) {
        return 0u;
    }
    unsigned a = s->pending;
    s->pending = 0u;
    return a;
}

void rgds_input_remap_init_default(rgds_input_remap_t* remap) {
    if (remap == NULL) {
        return;
    }
    memset(remap, 0, sizeof(*remap));
    remap->button_to_action[RGDS_PAD_BTN_A] = RGDS_ACT_A;
    remap->button_to_action[RGDS_PAD_BTN_B] = RGDS_ACT_B;
    remap->button_to_action[RGDS_PAD_BTN_X] = RGDS_ACT_CDOWN;
    remap->button_to_action[RGDS_PAD_BTN_Y] = RGDS_ACT_CLEFT;
    remap->button_to_action[RGDS_PAD_BTN_L] = RGDS_ACT_L;
    remap->button_to_action[RGDS_PAD_BTN_R] = RGDS_ACT_R;
    remap->button_to_action[RGDS_PAD_BTN_L2] = RGDS_ACT_Z;
    remap->button_to_action[RGDS_PAD_BTN_R2] = RGDS_ACT_CRIGHT;
    remap->button_to_action[RGDS_PAD_BTN_START] = RGDS_ACT_START;
    remap->button_to_action[RGDS_PAD_BTN_DPAD_UP] = RGDS_ACT_DUP;
    remap->button_to_action[RGDS_PAD_BTN_DPAD_DOWN] = RGDS_ACT_DDOWN;
    remap->button_to_action[RGDS_PAD_BTN_DPAD_LEFT] = RGDS_ACT_DLEFT;
    remap->button_to_action[RGDS_PAD_BTN_DPAD_RIGHT] = RGDS_ACT_DRIGHT;
}

rgds_status_t rgds_input_remap_set(
    rgds_input_remap_t* remap,
    unsigned physical_button,
    rgds_n64_action_t action) {
    if (remap == NULL ||
        physical_button >= RGDS_PRESENTATION_MAX_BUTTONS ||
        action < RGDS_ACT_NONE ||
        action >= RGDS_ACT_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    remap->button_to_action[physical_button] = (uint8_t)action;
    return RGDS_OK;
}

uint16_t rgds_input_remap_apply(
    const rgds_input_remap_t* remap,
    const rgds_banana_hotkeys_t* hotkeys,
    uint32_t physical_buttons_mask) {
    if (remap == NULL) {
        return 0u;
    }
    uint16_t out = 0u;
    for (unsigned btn = 0u; btn < RGDS_PRESENTATION_MAX_BUTTONS; btn++) {
        if ((physical_buttons_mask & (UINT32_C(1) << btn)) == 0u) {
            continue;
        }
        if (hotkeys != NULL && rgds_hotkeys_blocks(hotkeys, btn)) {
            continue;
        }
        out |= rgds_n64_action_mask(remap->button_to_action[btn]);
    }
    return out;
}

/* --------------------------------------------------------------------------
 * Presentation Context & RGDS_SUBSYS_INPUT Integration
 * -------------------------------------------------------------------------- */

rgds_status_t rgds_presentation_init(rgds_presentation_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->layout_mode = RGDS_LAYOUT_STACKED;
    rgds_touch_reset(&ctx->touch);
    rgds_physical_latch_reset(&ctx->latch);
    rgds_physical_latch_bind(&ctx->latch, 1, 0);
    rgds_hotkeys_reset(&ctx->hotkeys);
    rgds_input_remap_init_default(&ctx->remap);

    ctx->left_analog = (rgds_analog_config_t){
        .mode = RGDS_DEADZONE_RADIAL,
        .deadzone_pct = 15,
        .sensitivity_pct = 100,
        .max_out = 80
    };
    ctx->right_analog = (rgds_analog_config_t){
        .mode = RGDS_DEADZONE_RADIAL,
        .deadzone_pct = 15,
        .sensitivity_pct = 100,
        .max_out = 80
    };

    ctx->initialized = 1;
    return RGDS_OK;
}

void rgds_presentation_shutdown(rgds_presentation_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
}

rgds_status_t rgds_presentation_set_layout_mode(
    rgds_presentation_ctx_t* ctx,
    rgds_layout_mode_t mode) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (mode < RGDS_LAYOUT_STACKED || mode > RGDS_LAYOUT_SIDE_BY_SIDE) {
        return RGDS_ERR_INVALID_ARG;
    }
    ctx->layout_mode = mode;
    return RGDS_OK;
}

rgds_status_t rgds_presentation_set_bottom_callback(
    rgds_presentation_ctx_t* ctx,
    rgds_bottom_content_fn content_fn,
    void* content_ctx,
    rgds_bottom_touch_fn touch_fn,
    void* touch_ctx,
    uint64_t interval_ns) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    ctx->bottom_content = content_fn;
    ctx->bottom_content_ctx = content_ctx;
    ctx->bottom_touch = touch_fn;
    ctx->bottom_touch_ctx = touch_ctx;
    rgds_dobra_panel_clear(&ctx->bottom_panel);
    ctx->bottom_panel.interval_ns = interval_ns;
    return RGDS_OK;
}

rgds_status_t rgds_presentation_set_rumble(
    rgds_presentation_ctx_t* ctx,
    rgds_rumble_fn rumble_fn,
    void* rumble_ctx) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    ctx->rumble_cb = rumble_fn;
    ctx->rumble_ctx = rumble_ctx;
    return RGDS_OK;
}

rgds_status_t rgds_presentation_trigger_rumble(
    rgds_presentation_ctx_t* ctx,
    uint16_t low_freq,
    uint16_t high_freq,
    uint32_t duration_ms) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (ctx->rumble_cb == NULL) {
        return RGDS_ERR_UNIMPLEMENTED;
    }
    ctx->rumble_cb(ctx->rumble_ctx, low_freq, high_freq, duration_ms);
    return RGDS_OK;
}

rgds_status_t rgds_presentation_set_external_poll(
    rgds_presentation_ctx_t* ctx,
    rgds_input_poll_fn poll_fn,
    void* poll_ctx) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    ctx->external_poll = poll_fn;
    ctx->external_poll_ctx = poll_ctx;
    return RGDS_OK;
}

rgds_status_t rgds_presentation_feed_button(
    rgds_presentation_ctx_t* ctx,
    unsigned button,
    int down) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (button >= RGDS_PRESENTATION_MAX_BUTTONS) {
        return RGDS_ERR_INVALID_ARG;
    }

    uint32_t bit = UINT32_C(1) << button;
    int was_down = (ctx->raw_buttons & bit) != 0u;
    if (down) {
        ctx->raw_buttons |= bit;
    } else {
        ctx->raw_buttons &= ~bit;
    }

    rgds_hotkeys_event(
        &ctx->hotkeys,
        button,
        down ? 1 : 0,
        RGDS_PAD_BTN_GUIDE,
        RGDS_PAD_BTN_START);

    if (down && button == RGDS_PAD_BTN_GUIDE) {
        rgds_physical_latch_reset(&ctx->latch);
    }

    if (down && !was_down && !rgds_hotkeys_blocks(&ctx->hotkeys, button)) {
        uint16_t mask = rgds_n64_action_mask(ctx->remap.button_to_action[button]);
        rgds_physical_latch_down(&ctx->latch, ctx->latch.instance, mask);
    }

    return RGDS_OK;
}

rgds_status_t rgds_presentation_feed_f2(
    rgds_presentation_ctx_t* ctx,
    int down) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    int start_down = (ctx->raw_buttons & (UINT32_C(1) << RGDS_PAD_BTN_START)) != 0u;
    rgds_hotkeys_f2_event(&ctx->hotkeys, down ? 1 : 0, RGDS_PAD_BTN_START, start_down);
    if (down) {
        rgds_physical_latch_reset(&ctx->latch);
    }
    return RGDS_OK;
}

rgds_status_t rgds_presentation_feed_analogs(
    rgds_presentation_ctx_t* ctx,
    int lx,
    int ly,
    int rx,
    int ry) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    ctx->raw_lx = lx;
    ctx->raw_ly = ly;
    ctx->raw_rx = rx;
    ctx->raw_ry = ry;
    return RGDS_OK;
}

rgds_status_t rgds_presentation_feed_touch(
    rgds_presentation_ctx_t* ctx,
    int event,
    int64_t contact,
    int x,
    int y,
    int drawable_w,
    int drawable_h,
    unsigned rotation) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (event != RGDS_TOUCH_DOWN && event != RGDS_TOUCH_MOVE && event != RGDS_TOUCH_UP) {
        return RGDS_ERR_INVALID_ARG;
    }
    int ok = rgds_touch_stacked_rotated(
        &ctx->touch, event, contact, x, y, drawable_w, drawable_h, rotation);
    if (ok && ctx->bottom_touch != NULL) {
        ctx->bottom_touch(ctx->bottom_touch_ctx, event, ctx->touch.x, ctx->touch.y);
    }
    return ok ? RGDS_OK : RGDS_ERR_INVALID_ARG;
}

rgds_status_t rgds_presentation_sample_pad(
    rgds_presentation_ctx_t* ctx,
    rgds_pad_snapshot_t* out_pad) {
    if (ctx == NULL || !ctx->initialized || out_pad == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    memset(out_pad, 0, sizeof(*out_pad));

    uint16_t held = rgds_input_remap_apply(&ctx->remap, &ctx->hotkeys, ctx->raw_buttons);
    out_pad->buttons = rgds_physical_latch_commit(&ctx->latch, held);
    out_pad->hotkeys = rgds_hotkeys_take(&ctx->hotkeys);

    rgds_condition_stick(&ctx->left_analog, ctx->raw_lx, ctx->raw_ly, &out_pad->stick_x, &out_pad->stick_y);
    rgds_condition_stick(&ctx->right_analog, ctx->raw_rx, ctx->raw_ry, &out_pad->cam_x, &out_pad->cam_y);
    rgds_physical_filter_camera(ctx->is_builtin_pad, &out_pad->cam_x, &out_pad->cam_y);

    return RGDS_OK;
}

rgds_dobra_result_t rgds_presentation_render_frame(
    rgds_presentation_ctx_t* ctx,
    uint64_t now_ns,
    int drawable_w,
    int drawable_h,
    int top_w,
    int top_h,
    const rgds_dobra_layer_t* top_layer,
    const rgds_dobra_backend_t* backend,
    void* backend_user) {
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_DOBRA_BAD_FRAME;
    }

    const rgds_dobra_layer_t* bottom_layer = NULL;
    if (ctx->layout_mode != RGDS_LAYOUT_TOP_ONLY && ctx->bottom_content != NULL) {
        if (rgds_dobra_panel_due(&ctx->bottom_panel, now_ns)) {
            rgds_dobra_layer_t produced = {0};
            int updated = 0;
            rgds_status_t st = ctx->bottom_content(
                ctx->bottom_content_ctx, now_ns, &produced, &updated);
            if (st == RGDS_OK && updated) {
                (void)rgds_dobra_panel_publish(&ctx->bottom_panel, &produced, now_ns);
            }
        }
        bottom_layer = rgds_dobra_panel_layer(&ctx->bottom_panel);
    }

    return rgds_dobra_present_mode(
        &ctx->output,
        ctx->layout_mode,
        drawable_w,
        drawable_h,
        top_w,
        top_h,
        top_layer,
        bottom_layer,
        backend,
        backend_user);
}

static rgds_status_t input_vtable_poll(void* impl_ctx) {
    rgds_presentation_ctx_t* ctx = (rgds_presentation_ctx_t*)impl_ctx;
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (ctx->external_poll != NULL) {
        return ctx->external_poll(ctx->external_poll_ctx);
    }
    return RGDS_OK;
}

static rgds_status_t input_vtable_read_touch(
    void* impl_ctx,
    int32_t* out_x,
    int32_t* out_y,
    int32_t* out_pressed) {
    rgds_presentation_ctx_t* ctx = (rgds_presentation_ctx_t*)impl_ctx;
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (out_x == NULL || out_y == NULL || out_pressed == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_x = ctx->touch.x;
    *out_y = ctx->touch.y;
    *out_pressed = ctx->touch.held ? 1 : 0;
    return RGDS_OK;
}

static const rgds_input_vtable_t g_input_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_input_vtable_t),
    .poll = input_vtable_poll,
    .read_touch = input_vtable_read_touch
};

static rgds_status_t input_subsys_init(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    return rgds_presentation_init((rgds_presentation_ctx_t*)impl_ctx);
}

static void input_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    rgds_presentation_shutdown((rgds_presentation_ctx_t*)impl_ctx);
}

static rgds_status_t input_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    rgds_presentation_ctx_t* ctx = (rgds_presentation_ctx_t*)impl_ctx;
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    rgds_hotkeys_reset(&ctx->hotkeys);
    rgds_physical_latch_reset(&ctx->latch);
    rgds_touch_reset(&ctx->touch);
    ctx->raw_buttons = 0u;
    return RGDS_OK;
}

static rgds_status_t input_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)runtime_ctx;
    rgds_presentation_ctx_t* ctx = (rgds_presentation_ctx_t*)impl_ctx;
    if (ctx == NULL || !ctx->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    memset(&ctx->pacer, 0, sizeof(ctx->pacer));
    rgds_dobra_panel_dirty(&ctx->bottom_panel);
    return RGDS_OK;
}

static rgds_subsystem_desc_t g_input_subsys_desc = {
    .id = RGDS_SUBSYS_INPUT,
    .name = "input_presentation",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 1u,
    .deps = { RGDS_SUBSYS_CORE },
    .init = input_subsys_init,
    .shutdown = input_subsys_shutdown,
    .suspend = input_subsys_suspend,
    .resume = input_subsys_resume,
    .impl_ctx = NULL,
    .vtable = &g_input_vtable
};

const rgds_subsystem_desc_t* rgds_presentation_subsystem_descriptor(
    rgds_presentation_ctx_t* pres_ctx) {
    g_input_subsys_desc.impl_ctx = pres_ctx;
    return &g_input_subsys_desc;
}

rgds_status_t rgds_presentation_subsystem_register(
    rgds_runtime_ctx_t* runtime,
    rgds_presentation_ctx_t* pres_ctx) {
    if (runtime == NULL || pres_ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_subsystem_desc_t desc = g_input_subsys_desc;
    desc.impl_ctx = pres_ctx;
    return rgds_runtime_register_subsystem(runtime, &desc);
}
