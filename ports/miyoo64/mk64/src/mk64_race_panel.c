#include "mk64_race_panel.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int valid_int16(int n) { return n >= INT16_MIN && n <= INT16_MAX; }

bool mk64_hud_capture(Mk64RaceHud *out, const Mk64HudInput *in)
{
    if (!out)
        return false;
    /* Reuse an existing snapshot without clearing the whole map on inactive
     * frames. Metadata invalidates the old untouched texture storage. */
    out->active = false;
    out->map_width = out->map_height = 0;
    out->racer_count = 0;
    if (!in || !in->active || in->mode < MK64_HUD_GP || in->mode > MK64_HUD_BATTLE)
        return false;
    out->active = true;
    out->mode = in->mode;
    out->mirrored = in->mirrored;
    out->time_valid = in->time_valid && in->mode != MK64_HUD_BATTLE;
    out->finished = in->finished && in->mode != MK64_HUD_BATTLE;
    out->time_cs = in->time_cs;
    out->max_laps = in->mode == MK64_HUD_BATTLE || in->max_laps > 9 ? 0 : in->max_laps;
    out->lap = in->lap && in->lap <= out->max_laps ? in->lap : 0;
    if (in->outline_i4 && in->width > 0 && !(in->width & 1) && in->width <= MK64_HUD_MAP_MAX &&
        in->height > 0 && in->height <= MK64_HUD_MAP_MAX &&
        valid_int16(in->map_x) && valid_int16(in->map_y) && valid_int16(in->finish_y_offset)) {
        size_t needed = (size_t)(in->width / 2) * (size_t)in->height;
        if (needed <= in->outline_size) {
            memcpy(out->outline_i4, in->outline_i4, needed);
            out->map_width = (uint16_t)in->width;
            out->map_height = (uint16_t)in->height;
        }
    }
    out->finish_x = (int16_t)(in->map_x >= 0 && in->map_x < out->map_width ? in->map_x : -1);
    const int finish_y = valid_int16(in->map_y) && valid_int16(in->finish_y_offset) ?
        in->map_y + in->finish_y_offset : -1;
    out->finish_y = (int16_t)(finish_y >= 0 && finish_y < out->map_height ? finish_y : -1);
    const bool ranked = in->mode == MK64_HUD_GP || in->mode == MK64_HUD_VERSUS;
    for (unsigned i = 0; i < in->racer_count && i < MK64_HUD_RACERS; ++i) {
        const Mk64HudRacerInput *src = &in->racers[i];
        if (src->kind > MK64_HUD_GHOST)
            continue;
        Mk64HudRacer *r = &out->racers[out->racer_count++];
        *r = (Mk64HudRacer){.character=src->character, .seat=src->seat, .kind=src->kind,
            .rank=ranked && src->kind != MK64_HUD_GHOST && src->rank <= MK64_HUD_RACERS ? src->rank : 0};
        const float x = src->world_x * in->marker_scale;
        const float y = src->world_z * in->marker_scale;
        if (out->map_width && in->marker_scale > 0 && isfinite(x) && isfinite(y) &&
            x >= INT16_MIN && x <= INT16_MAX && y >= INT16_MIN && y <= INT16_MAX) {
            const int mx = in->map_x + (int)x;
            const int my = in->map_y + (int)y;
            if (mx >= 0 && mx < out->map_width && my >= 0 && my < out->map_height) {
                r->x = (int16_t)mx;
                r->y = (int16_t)my;
                r->on_map = true;
            }
        }
    }
    return true;
}

typedef struct { uint32_t *pixels; size_t stride; } Surface;

static void fill(Surface s, int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > MK64_HUD_W) w = MK64_HUD_W - x;
    if (y + h > MK64_HUD_H) h = MK64_HUD_H - y;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            s.pixels[(size_t)(y + j) * s.stride + (size_t)(x + i)] = color;
}

/* A small original block font; glyphs are row bitmasks, not copied assets. */
static const uint8_t letters[26][7] = {
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31}
};
static const uint8_t digits[10][7] = {
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14}
};

static void text(Surface s, int x, int y, int scale, const char *message, uint32_t color)
{
    static const uint8_t blank[7] = {0};
    static const uint8_t slash[7] = {1,2,2,4,8,8,16};
    static const uint8_t dash[7] = {0,0,0,14};
    static const uint8_t colon[7] = {0,0,4,0,4};
    static const uint8_t dot[7] = {0,0,0,0,0,0,4};
    for (; *message; ++message, x += 6 * scale) {
        const char c = *message;
        const uint8_t *glyph = c >= 'A' && c <= 'Z' ? letters[c - 'A'] :
            c >= '0' && c <= '9' ? digits[c - '0'] :
            c == '/' ? slash : c == '-' ? dash : c == ':' ? colon : c == '.' ? dot : blank;
        for (int j = 0; j < 7; ++j)
            for (int i = 0; i < 5; ++i)
                if (glyph[j] & (16 >> i))
                    fill(s, x + i * scale, y + j * scale, scale, scale, color);
    }
}

static const uint32_t kart_color[8] = {
    0xffca3441, 0xff368b56, 0xff78a64a, 0xff507fbe,
    0xff964c31, 0xffad842b, 0xffbf6098, 0xff9a6a35
};

static uint32_t color_for(unsigned character)
{
    return character < 8 ? kart_color[character] : 0xff647a8e;
}

static uint8_t outline_pixel(const Mk64RaceHud *hud, int x, int y)
{
    if (hud->mirrored)
        x = hud->map_width - 1 - x;
    const uint8_t pair = hud->outline_i4[((size_t)y * hud->map_width + (size_t)x) / 2];
    return x & 1 ? pair & 15 : pair >> 4;
}

static void draw_map(Surface s, const Mk64RaceHud *hud)
{
    const int x = 111, y = 55, w = 203, h = 176;
    fill(s, x, y, w, h, 0xffa6bdc7);
    fill(s, x+1, y+1, w-2, h-2, 0xffdbe9e9);
    if (!hud->map_width || !hud->map_height ||
        hud->map_width > MK64_HUD_MAP_MAX || hud->map_height > MK64_HUD_MAP_MAX ||
        (hud->map_width & 1)) {
        text(s, x + 10, y + h / 2, 2, "MAP UNAVAILABLE", 0xff47586a);
        return;
    }
    const int max_w = w - 24, max_h = h - 24;
    int sw = max_w, sh = max_w * hud->map_height / hud->map_width;
    if (sh > max_h) {
        sh = max_h;
        sw = max_h * hud->map_width / hud->map_height;
    }
    if (sh < 1) sh = 1;
    if (sw < 1) sw = 1;
    const int left = x + (w - sw) / 2, top = y + (h - sh) / 2;
    for (int dy = 0; dy < sh; ++dy) {
        const int sy = dy * hud->map_height / sh;
        uint32_t *row = s.pixels + (size_t)(top + dy) * s.stride + (size_t)left;
        for (int dx = 0; dx < sw; ++dx) {
            const int sx = dx * hud->map_width / sw;
            const unsigned intensity = outline_pixel(hud, sx, sy);
            if (intensity) {
                /* I4 is the donor silhouette: darkens the inset with a
                 * 16-level ramp. No derived textures distributed. */
                const unsigned r = 219 - intensity * 10;
                const unsigned g = 233 - intensity * 9;
                const unsigned b = 233 - intensity * 7;
                row[dx] = UINT32_C(0xff000000) | (r << 16) | (g << 8) | b;
            }
        }
    }
    if (hud->finish_x >= 0 && hud->finish_x < hud->map_width &&
        hud->finish_y >= 0 && hud->finish_y < hud->map_height) {
        const int fx = left + (2 * hud->finish_x + 1) * sw / (2 * hud->map_width);
        const int fy = top + (2 * hud->finish_y + 1) * sh / (2 * hud->map_height);
        fill(s, fx-3, fy-3, 7, 7, 0xfff2f5f0);
        fill(s, fx-2, fy-2, 3, 3, 0xff292f34);
        fill(s, fx+1, fy+1, 2, 2, 0xff292f34);
    }
    for (int layer = MK64_HUD_CPU; layer <= MK64_HUD_GHOST; ++layer) {
        const int kind = layer == 0 ? MK64_HUD_CPU : layer == 1 ? MK64_HUD_GHOST : MK64_HUD_HUMAN;
        for (unsigned i = 0; i < hud->racer_count && i < MK64_HUD_RACERS; ++i) {
            const Mk64HudRacer *r = &hud->racers[i];
            if (!r->on_map || r->kind != kind || r->x < 0 || r->y < 0 ||
                r->x >= hud->map_width || r->y >= hud->map_height)
                continue;
            const int mx = left + (2 * r->x + 1) * sw / (2 * hud->map_width);
            const int my = top + (2 * r->y + 1) * sh / (2 * hud->map_height);
            const bool human = kind == MK64_HUD_HUMAN;
            const int z = human ? 4 : 2;
            fill(s, mx-z-1, my-z-1, 2*z+3, 2*z+3, 0xfff9fcf6);
            fill(s, mx-z, my-z, 2*z+1, 2*z+1,
                 kind == MK64_HUD_GHOST ? 0xffa7a1b4 : color_for(r->character));
        }
    }
}

bool mk64_hud_draw(const Mk64RaceHud *hud, uint32_t *pixels, size_t stride, size_t capacity)
{
    if (!hud || !hud->active || !pixels || stride < MK64_HUD_W || stride > capacity / MK64_HUD_H ||
        hud->mode < MK64_HUD_GP || hud->mode > MK64_HUD_BATTLE)
        return false;
    static const char *const mode[] = {"GRAND PRIX", "TIME TRIAL", "VERSUS", "BATTLE"};
    static const char *const driver[] = {"MARIO","LUIGI","YOSHI","TOAD","DK","WARIO","PEACH","BOWSER"};
    const bool ranked = hud->mode == MK64_HUD_GP || hud->mode == MK64_HUD_VERSUS;
    Surface s = {pixels, stride};
    fill(s, 0, 0, MK64_HUD_W, MK64_HUD_H, 0xffe8edee);
    fill(s, 0, 0, MK64_HUD_W, 31, 0xff263951);
    fill(s, 0, 30, MK64_HUD_W, 3, 0xffcbd7dc);
    text(s, 8, 8, 2, mode[hud->mode], 0xfff9fdfb);
    char time[12], lap[12];
    if (hud->time_valid) {
        const uint32_t cs = hud->time_cs <= 599999 ? hud->time_cs : 599999;
        snprintf(time, sizeof(time), "%02u:%02u.%02u", (unsigned)(cs/6000),
                 (unsigned)(cs/100%60), (unsigned)(cs%100));
        text(s, 126, 8, 2, time, 0xffedf8fb);
    }
    if (hud->finished)
        text(s, 250, 10, 1, "FINISHED", 0xfffbeca1);
    else if (hud->lap && hud->lap <= hud->max_laps && hud->max_laps <= 9) {
        snprintf(lap, sizeof lap, "LAP %u/%u", hud->lap, hud->max_laps);
        text(s, 230, 8, 2, lap, 0xfff9fdfb);
    }
    text(s, 9, 40, 1, ranked ? "STANDINGS" : "DRIVERS", 0xff3d5367);
    text(s, 113, 40, 1, hud->mirrored ? "COURSE MAP  MIRROR" : "COURSE MAP", 0xff3d5367);
    unsigned nrows = 0;
    for (unsigned rank = 1; rank <= MK64_HUD_RACERS; ++rank) {
        const Mk64HudRacer *selected = NULL;
        for (unsigned i = 0; i < hud->racer_count && i < MK64_HUD_RACERS; ++i) {
            const Mk64HudRacer *r = &hud->racers[i];
            if ((ranked && r->rank == rank && r->kind != MK64_HUD_GHOST) ||
                (!ranked && rank == i + 1)) {
                selected = r;
                break;
            }
        }
        if (!selected)
            continue;
        const int row = ranked ? (int)rank - 1 : (int)nrows;
        ++nrows;
        const int y = 55 + row*22;
        const bool human = selected->kind == MK64_HUD_HUMAN;
        fill(s, 6, y, 99, 20, human ? 0xffaac8d4 : 0xffc4d2d8);
        fill(s, 6, y+1, 99, 17, human ? 0xffd5edf7 : 0xfff3f6f6);
        fill(s, 6, y+1, 3, 17, color_for(selected->character));
        if (ranked) {
            const char serial[2] = {(char)('0' + rank), 0};
            text(s, 12, y+3, 2, serial, 0xff28384b);
        } else if (human && selected->seat <= 3) {
            const char p[3] = {'P', (char)('1' + selected->seat), 0};
            text(s, 11, y+5, 1, p, 0xff28384b);
        }
        const char *label = selected->kind == MK64_HUD_GHOST ? "GHOST" :
            selected->character < 8 ? driver[selected->character] : "KART";
        text(s, 25, y+3, 2, label, 0xff28384b);
    }
    draw_map(s, hud);
    return true;
}
