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
    out->portrait_mask = 0;
    out->header_valid = out->item_valid = out->place_valid = false;
    out->allow_moves = out->timer_movable = false;
    if (!in || !in->active || in->mode < MK64_HUD_GP || in->mode > MK64_HUD_BATTLE)
        return false;
    out->active = true;
    out->allow_moves = in->allow_moves;
    out->timer_movable = in->timer_movable;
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
        *r = (Mk64HudRacer){.character=src->character, .seat=src->seat, .kind=src->kind, .hidden=ranked && src->hidden,
            .spin_phase=src->spin_phase<15 ? src->spin_phase : 0,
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

static void draw_map(Surface s, const Mk64RaceHud *hud, bool native)
{
    const int x = native ? 164 : 111, y = native ? 45 : 55;
    const int w = native ? 150 : 203, h = native ? 185 : 176;
    if (!native) {
        fill(s, x, y, w, h, 0xffa6bdc7);
        fill(s, x+1, y+1, w-2, h-2, 0xffdbe9e9);
    }
    if (!hud->map_width || !hud->map_height ||
        hud->map_width > MK64_HUD_MAP_MAX || hud->map_height > MK64_HUD_MAP_MAX ||
        (hud->map_width & 1)) {
        text(s, x + 10, y + h / 2, 2, "MAP UNAVAILABLE", 0xff47586a);
        return;
    }
    const int max_w = w - (native ? 8 : 24), max_h = h - (native ? 8 : 24);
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
                if (native) {
                    const unsigned gray = 24 + intensity * 15;
                    row[dx] = UINT32_C(0xff000000) | gray * UINT32_C(0x010101);
                    continue;
                }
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
                 kind == MK64_HUD_GHOST || r->hidden ? 0xffa7a1b4 : color_for(r->character));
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
        text(s, 135, 8, 2, time, 0xffedf8fb);
    }
    if (hud->finished)
        text(s, 250, 10, 1, "FINISHED", 0xfffbeca1);
    else if (hud->lap && hud->lap <= hud->max_laps && hud->max_laps <= 9) {
        snprintf(lap, sizeof lap, "LAP %u/%u", hud->lap, hud->max_laps);
        text(s, 232, 8, 2, lap, 0xfff9fdfb);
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
        if (ranked && !selected->hidden) {
            const char serial[2] = {(char)('0' + rank), 0};
            text(s, 12, y+3, 2, serial, 0xff28384b);
        } else if (human && selected->seat <= 3) {
            const char p[3] = {'P', (char)('1' + selected->seat), 0};
            text(s, 11, y+5, 1, p, 0xff28384b);
        }
        const char *label = selected->hidden ? "UNKNOWN" : selected->kind == MK64_HUD_GHOST ? "GHOST" :
            selected->character < 8 ? driver[selected->character] : "KART";
        text(s, 29, y+3, 2, label, 0xff28384b);
    }
    draw_map(s, hud, false);
    return true;
}

/* The donor's texture importer reads palette and RGBA16 bytes in big-endian
 * order. Keep alpha separate until the final opaque panel is composed. */
static uint32_t rgba5551(const uint8_t *p)
{
    const unsigned v=(unsigned)p[0]<<8 | p[1];
    const unsigned r=(v>>11)&31, g=(v>>6)&31, b=(v>>1)&31;
    return ((v&1)?UINT32_C(0xff000000):0) |
        (((r<<3)|(r>>2))<<16) | (((g<<3)|(g>>2))<<8) | ((b<<3)|(b>>2));
}

bool mk64_hud_decode_rgba16(uint32_t *out, size_t pixels, const uint8_t *src, size_t bytes)
{
    if (!out || !src || !pixels || (bytes&1) || pixels!=bytes/2) return false;
    bool visible=false;
    for (size_t i=0;i<pixels;++i) {
        out[i]=rgba5551(src+i*2);
        visible |= (out[i]>>24)!=0;
    }
    return visible;
}

bool mk64_hud_decode_ci8(uint32_t *out, size_t pixels, const uint8_t *src, size_t bytes,
                        const uint8_t *palette, size_t palette_bytes)
{
    if (!out || !src || !palette || !pixels || bytes!=pixels || palette_bytes!=512) return false;
    bool visible=false;
    for (size_t i=0;i<pixels;++i) {
        out[i]=rgba5551(palette+2u*src[i]);
        visible |= (out[i]>>24)!=0;
    }
    return visible;
}

bool mk64_hud_set_portrait(Mk64RaceHud *hud, unsigned id, const uint8_t *indices,
    size_t index_bytes, const uint8_t *palette, size_t palette_bytes)
{
    if (!hud || id >= MK64_HUD_PORTRAITS) return false;
    hud->portrait_mask &= (uint16_t)~(1u << id);
    const bool visible=mk64_hud_decode_ci8(hud->portraits[id],MK64_HUD_PORTRAIT_PIXELS,
        indices,index_bytes,palette,palette_bytes);
    if (visible) hud->portrait_mask |= (uint16_t)(1u << id);
    return visible;
}

static const Mk64HudRacer *by_rank(const Mk64RaceHud *hud, unsigned rank)
{
    for (unsigned i=0; i<hud->racer_count && i<MK64_HUD_RACERS; ++i)
        if (hud->racers[i].rank == rank && hud->racers[i].kind != MK64_HUD_GHOST)
            return &hud->racers[i];
    return NULL;
}

/* Fixed-size bounded sprite blit with nearest sampling and binary alpha. */
static void sprite(Surface s,const uint32_t *art,int sw,int sh,int sx,int sy,
                   int rw,int rh,int x,int y,int w,int h)
{
    if (!art || sw<=0 || sh<=0 || sx<0 || sy<0 || rw<=0 || rh<=0 ||
        rw>sw-sx || rh>sh-sy || w<=0 || h<=0) return;
    for (int j=0;j<h;++j) for (int i=0;i<w;++i) {
        const uint32_t p=art[(sy+j*rh/h)*sw+sx+i*rw/w];
        const unsigned a=p>>24;
        if (!a || x+i<0 || x+i>=MK64_HUD_W || y+j<0 || y+j>=MK64_HUD_H) continue;
        uint32_t *dst=s.pixels+(size_t)(y+j)*s.stride+x+i;
        if (a==255) *dst=p;
        else {
            const uint32_t old=*dst;
            const unsigned r=(((p>>16)&255)*a+((old>>16)&255)*(255-a)+127)/255;
            const unsigned g=(((p>>8)&255)*a+((old>>8)&255)*(255-a)+127)/255;
            const unsigned b=((p&255)*a+(old&255)*(255-a)+127)/255;
            *dst=0xff000000u|(r<<16)|(g<<8)|b;
        }
    }
}

static void portrait(Surface s,const uint32_t *art,int x,int y,int size,unsigned phase,bool focus)
{
    if (!phase) {
        fill(s,x-2,y-2,size+4,size+4,focus ? 0xfff2ce50 : 0xff383b44);
        fill(s,x,y,size,size,0xff000000);
        sprite(s,art,32,32,0,0,32,32,x,y,size,size);
        return;
    }
    /* Rotate the backing and face together around their center. No changes to
     * racer state, no cumulative pixel rotation and no simulation-rate change. */
    const float a=(float)phase*(6.28318530718f/15.f);
    const float cs=cosf(a),sn=sinf(a),half=size*.5f;
    const int r=(size+4)*3/4;
    for (int j=-r;j<=r;++j) for (int i=-r;i<=r;++i) {
        const float u=(i+.5f)*cs+(j+.5f)*sn+half;
        const float v=-(i+.5f)*sn+(j+.5f)*cs+half;
        if (u < -2 || v < -2 || u >= size+2 || v >= size+2) continue;
        uint32_t p=focus ? 0xfff2ce50 : 0xff383b44;
        if (u>=0 && v>=0 && u<size && v<size) {
            const unsigned tx=(unsigned)(u*32/size),ty=(unsigned)(v*32/size);
            p=art[ty*32+tx];
            if (!(p>>24)) p=0xff000000;
        }
        fill(s,x+size/2+i,y+size/2+j,1,1,p);
    }
}

static void native_timer(Surface s,const Mk64RaceHud *hud)
{
    const uint32_t cs=hud->time_cs<=599999?hud->time_cs:599999;
    const unsigned glyphs[]={cs/60000,cs/6000%10,10,cs/1000%6,cs/100%10,11,cs/10%10,cs%10};
    sprite(s,hud->time_art,32,16,0,0,32,16,197,13,32,16);
    for (unsigned i=0;i<8;++i)
        sprite(s,hud->digits_art,104,16,(int)glyphs[i]*8,0,8,16,231+(int)i*8,13,8,16);
}

static bool native_ready(const Mk64RaceHud *hud)
{
    if (!hud || !hud->active || hud->mode < MK64_HUD_GP ||
        hud->mode >= MK64_HUD_BATTLE || !hud->map_width || !hud->map_height ||
        hud->map_width > MK64_HUD_MAP_MAX || hud->map_height > MK64_HUD_MAP_MAX ||
        (hud->map_width & 1)) return false;
    if (hud->mode != MK64_HUD_TIME_TRIAL) {
        if (!hud->portrait_mask) return false;
        for (unsigned i=1;i<=4;++i) {
            const Mk64HudRacer *r=by_rank(hud,i);
            if (!r) continue;
            const unsigned id=r->hidden?MK64_HUD_QUESTION:r->character;
            if (id>=MK64_HUD_PORTRAITS || !(hud->portrait_mask&(1u<<id))) return false;
        }
    }
    return true;
}

unsigned mk64_hud_layout_moves(const Mk64RaceHud *hud,enum Mk64HudLayout layout)
{
    if (layout<=MK64_LAYOUT_LEGACY || layout>=MK64_LAYOUT_CLASSIC ||
        !native_ready(hud) || !hud->allow_moves || hud->finished) return 0;
    unsigned bits=MK64_HUD_MOVE_MAP;
    if (hud->mode==MK64_HUD_GP) bits|=MK64_HUD_MOVE_STANDINGS;
    if (hud->header_valid && hud->time_valid && hud->timer_movable) bits|=MK64_HUD_MOVE_TIME;
    if (hud->header_valid && hud->lap>=1 && hud->lap<=3)
        bits|=layout==MK64_LAYOUT_MKDS?MK64_HUD_REPOS_LAP:MK64_HUD_MOVE_LAP;
    if (layout==MK64_LAYOUT_CLEAN) {
        if (hud->item_valid) bits|=MK64_HUD_MOVE_ITEM;
        if (hud->place_valid) bits|=MK64_HUD_MOVE_PLACE;
    } else if (layout==MK64_LAYOUT_MK7 && hud->place_valid) bits|=MK64_HUD_REPOS_PLACE;
    return bits;
}

bool mk64_hud_draw_native(const Mk64RaceHud *hud,uint32_t *pixels,size_t stride,size_t capacity)
{
    return mk64_hud_draw_layout(hud,MK64_LAYOUT_CLEAN,pixels,stride,capacity);
}

bool mk64_hud_draw_layout(const Mk64RaceHud *hud,enum Mk64HudLayout layout,
                          uint32_t *pixels,size_t stride,size_t capacity)
{
    if (!native_ready(hud) || !pixels || stride<MK64_HUD_W || stride>capacity/MK64_HUD_H ||
        layout<=MK64_LAYOUT_LEGACY || layout>MK64_LAYOUT_CLASSIC) return false;
    const bool ranked=hud->mode!=MK64_HUD_TIME_TRIAL;
    const Mk64HudRacer *slots[4]={0};
    if (ranked) for (unsigned i=0;i<4;++i) slots[i]=by_rank(hud,i+1);
    Surface s={pixels,stride};
    fill(s,0,0,MK64_HUD_W,MK64_HUD_H,0xff181a20);
    char label[20];
    if ((layout!=MK64_LAYOUT_MKDS || hud->finished) && hud->lap && hud->lap <= hud->max_laps && hud->max_laps <= 9) {
        snprintf(label,sizeof label,"LAP %u/%u",hud->lap,hud->max_laps);
        if (hud->header_valid && hud->lap<=3) {
            sprite(s,hud->lap_art,32,8,0,0,32,8,13,17,32,8);
            sprite(s,hud->lap_count_art,32,16,0,0,32,16,49,13,32,16);
        } else text(s,12,13,2,label,0xfff1dce7);
    }
    if (hud->time_valid) {
        const uint32_t cs=hud->time_cs <= 599999 ? hud->time_cs : 599999;
        snprintf(label,sizeof label,"%02u:%02u.%02u",(unsigned)(cs/6000),
            (unsigned)(cs/100%60),(unsigned)(cs%100));
        if (hud->header_valid) native_timer(s,hud);
        else text(s,208,13,2,label,0xffd0f3a4);
    }
    const bool lower_full=layout==MK64_LAYOUT_CLEAN || layout==MK64_LAYOUT_CLASSIC;
    if (lower_full && hud->item_valid && !hud->finished)
        sprite(s,hud->item_art,40,32,0,0,40,32,140,5,40,32);
    if (lower_full && hud->place_valid && !hud->finished)
        sprite(s,hud->place_art,80,40,0,0,80,40,76,188,80,40);
    if (ranked) {
        for (unsigned i=0; i<4; ++i) {
            const Mk64HudRacer *r=slots[i];
            if (!r) continue;
            const int size=hud->finished ? 48 : 40;
            const int x=hud->finished ? 14+(int)(i%2)*64 : 19;
            const int y=hud->finished ? 58+(int)(i/2)*65 : 48+(int)i*45;
            const bool focus=r->kind == MK64_HUD_HUMAN && !r->hidden;
            portrait(s,hud->portraits[r->hidden?MK64_HUD_QUESTION:r->character],x,y,size,
                     hud->finished || r->hidden ? 0 : r->spin_phase,focus);
            if (!r->hidden) {
                const char rank[2]={(char)('1'+i),0};
                fill(s,x,y+size-16,14,16,0xff181a20);
                if (hud->header_valid)
                    sprite(s,hud->digits_art,104,16,(int)(i+1)*8,0,8,16,x+2,y+size-16,8,16);
                else text(s,x+2,y+size-15,2,rank,0xfffff5c7);
            }
        }
    } else {
        text(s,14,66,2,"TIME TRIAL",0xfff1dce7);
    }
    draw_map(s,hud,true);
    return true;
}
