#include "rgds_menu_draw.h"

#include <stddef.h>

enum {
    INK = 0xf0f5ff, MUTED = 0xb9c7d9, OUTLINE = 0x49617a,
    PANEL = 0x131c27, ROW = 0x1b2939, FOCUS = 0x244c72,
    ACCENT = 0x76d7ff, SHADOW = 0x070b12
};

/* Column 0 is the highest bit of each 5-bit scanline. */
#define G(c) [(c) - ' ']
static const unsigned char font[95][7] = {
    G('A') = {14,17,17,31,17,17,17}, G('B') = {30,17,17,30,17,17,30},
    G('C') = {14,17,16,16,16,17,14}, G('D') = {30,17,17,17,17,17,30},
    G('E') = {31,16,16,30,16,16,31}, G('F') = {31,16,16,30,16,16,16},
    G('G') = {14,17,16,23,17,17,15}, G('H') = {17,17,17,31,17,17,17},
    G('I') = {14,4,4,4,4,4,14}, G('J') = {7,2,2,2,18,18,12},
    G('K') = {17,18,20,24,20,18,17}, G('L') = {16,16,16,16,16,16,31},
    G('M') = {17,27,21,21,17,17,17}, G('N') = {17,25,21,19,17,17,17},
    G('O') = {14,17,17,17,17,17,14}, G('P') = {30,17,17,30,16,16,16},
    G('Q') = {14,17,17,17,21,18,13}, G('R') = {30,17,17,30,20,18,17},
    G('S') = {15,16,16,14,1,1,30}, G('T') = {31,4,4,4,4,4,4},
    G('U') = {17,17,17,17,17,17,14}, G('V') = {17,17,17,17,17,10,4},
    G('W') = {17,17,17,21,21,27,17}, G('X') = {17,17,10,4,10,17,17},
    G('Y') = {17,17,10,4,4,4,4}, G('Z') = {31,1,2,4,8,16,31},
    G('0') = {14,17,19,21,25,17,14}, G('1') = {4,12,4,4,4,4,14},
    G('2') = {14,17,1,2,4,8,31}, G('3') = {30,1,1,14,1,1,30},
    G('4') = {2,6,10,18,31,2,2}, G('5') = {31,16,16,30,1,1,30},
    G('6') = {14,16,16,30,17,17,14}, G('7') = {31,1,2,4,8,8,8},
    G('8') = {14,17,17,14,17,17,14}, G('9') = {14,17,17,15,1,1,14},
    G('!') = {4,4,4,4,4,0,4}, G('"') = {10,10,10,0,0,0,0},
    G('#') = {10,31,10,10,31,10,0}, G('%') = {17,2,4,8,17,0,0},
    G('&') = {12,18,20,8,21,18,13}, G('\'') = {4,4,8,0,0,0,0},
    G('(') = {2,4,8,8,8,4,2}, G(')') = {8,4,2,2,2,4,8},
    G('*') = {0,21,14,31,14,21,0}, G('+') = {0,4,4,31,4,4,0},
    G(',') = {0,0,0,0,0,4,8}, G('-') = {0,0,0,31,0,0,0},
    G('.') = {0,0,0,0,0,0,4}, G('/') = {1,1,2,4,8,16,16},
    G(':') = {0,4,0,0,4,0,0}, G(';') = {0,4,0,0,4,4,8},
    G('<') = {1,2,4,8,4,2,1}, G('=') = {0,0,31,0,31,0,0},
    G('>') = {16,8,4,2,4,8,16}, G('?') = {14,17,1,2,4,0,4},
    G('[') = {14,8,8,8,8,8,14}, G('\\') = {16,16,8,4,2,1,1},
    G(']') = {14,2,2,2,2,2,14}, G('_') = {0,0,0,0,0,0,31},
    G('|') = {4,4,4,4,4,4,4}, G('@') = {14,17,23,21,23,16,15},
    G('$') = {4,15,20,14,5,30,4}, G('^') = {4,10,17,0,0,0,0},
    G('`') = {8,4,0,0,0,0,0}, G('{') = {3,4,4,8,4,4,3},
    G('}') = {24,4,4,2,4,4,24}, G('~') = {0,0,0,9,22,0,0}
};
#undef G

struct Panel {
    RgdsMenuRect rect;
    void *ctx;
    int w, h;
};

static int min_i(int a, int b) { return a < b ? a : b; }
static int max_i(int a, int b) { return a > b ? a : b; }

static void box(const struct Panel *p, int x, int y, int w, int h, unsigned color)
{
    /* All internal origins are nonnegative. Compare against remaining extent
     * rather than adding x + w, so out-of-range inputs cannot wrap. */
    if (x < 0 || y < 0 || x >= p->w || y >= p->h || w <= 0 || h <= 0)
        return;
    p->rect(p->ctx, x, y, min_i(w, p->w - x), min_i(h, p->h - y), color);
}

static int scale_for(int w, int h)
{
    return max_i(1, min_i(8, min_i(w / 160, h / 112)));
}

static int label_length(const char *s, int limit)
{
    int n = 0;
    if (s)
        while (n < limit && s[n])
            ++n;
    return n;
}

static void letter(const struct Panel *p, int x, int y, int scale,
                   unsigned char c, unsigned color)
{
    const unsigned char *glyph;
    if (c >= 'a' && c <= 'z')
        c = (unsigned char)(c - ('a' - 'A'));
    if (c == ' ')
        return;
    if (c < ' ' || c > '~')
        c = '?';
    glyph = font[c - ' '];
    /* Merge adjacent scanlines that have exactly the same shape; static
     * backend only receives contiguous filled runs, never individual pixels. */
    for (int y0 = 0; y0 < 7;) {
        const unsigned bits = glyph[y0];
        int y1 = y0 + 1;
        while (y1 < 7 && glyph[y1] == bits)
            ++y1;
        for (int x0 = 0; x0 < 5;) {
            if (!(bits & (16u >> x0))) {
                ++x0;
            } else {
                int x1 = x0 + 1;
                while (x1 < 5 && (bits & (16u >> x1)))
                    ++x1;
                box(p, x + x0 * scale, y + y0 * scale,
                    (x1 - x0) * scale, (y1 - y0) * scale, color);
                x0 = x1;
            }
        }
        y0 = y1;
    }
}

static void label(const struct Panel *p, int x, int y, int width, int scale,
                  const char *s, unsigned color)
{
    const int advance = 6 * scale, limit = width / advance;
    const int n = label_length(s, limit);
    const int truncated = n > 0 && n == limit && s[n] != '\0';
    for (int i = 0; i < n; ++i) {
        const unsigned char c = truncated && i >= n - 3 ? '.' : (unsigned char)s[i];
        letter(p, x + i * advance, y, scale, c, color);
    }
}

void rgds_menu_draw_details(RgdsMenuRect rect, void *ctx, int width, int height,
                            const char *title, const char *const *rows,
                            int row_count, int selected, const char *footer,
                            const char *detail, const char *note)
{
    if (!rect || width < 56 || height < 50)
        return;

    const struct Panel p = {rect, ctx, width, height};
    const int s = scale_for(width, height), pitch = 12 * s, pad = 5 * s;
    const int header = 17 * s, foot = footer && *footer ? 13 * s : 4 * s;
    const int small = max_i(1, s / 2);
    /* Very short fallback surfaces keep room for navigation. */
    const int extra = (detail || note) && height >= header + foot + 3 * pitch + 20 * small
        ? 20 * small : 0;
    const int count = rows && row_count > 0 ? row_count : 0;
    const int visible = min_i(count, max_i(0, (height - 4 * s - header - foot - extra) / pitch));
    const int chosen = count > 0 && selected >= 0 && selected < count ? selected : -1;
    const int first = visible > 0 && chosen >= 0
        ? min_i(max_i(0, chosen - visible / 2), count - visible) : 0;
    const int w = width - width / 8;
    const int h = header + visible * pitch + foot + extra;
    const int x = (width - w) / 2, y = (height - h) / 2;

    box(&p, x + 2 * s, y + 2 * s, w, h, SHADOW);
    box(&p, x, y, w, h, OUTLINE);
    box(&p, x + s, y + s, w - 2 * s, h - 2 * s, PANEL);
    box(&p, x + s, y + s, w - 2 * s, s, ACCENT);
    label(&p, x + pad, y + 5 * s, w - 2 * pad, s, title, INK);
    for (int i = 0; i < visible; ++i) {
        const int item = first + i;
        const int ry = y + header + i * pitch;
        const int focused = chosen == item;
        box(&p, x + pad, ry, w - 2 * pad, pitch - s, focused ? FOCUS : ROW);
        if (focused)
            box(&p, x + pad, ry, s, pitch - s, ACCENT);
        label(&p, x + pad + 3 * s, ry + 2 * s, w - 2 * pad - 5 * s, s,
              rows[item], focused ? INK : MUTED);
    }
    if (visible > 0 && count > visible) {
        const int tx = x + w - 3 * s;
        const int ty = y + header;
        const int track = visible * pitch - s;
        const int thumb = max_i(s, (int)((long long)track * visible / count));
        const int offset = (int)((long long)(track - thumb) * first / (count - visible));
        box(&p, tx, ty, s, track, OUTLINE);
        box(&p, tx, ty + offset, s, thumb, ACCENT);
    }
    if (extra) {
        const int dy = y + header + visible * pitch;
        box(&p, x + pad, dy, w - 2 * pad, extra, SHADOW);
        label(&p, x + pad + 2 * small, dy + 2 * small, w - 2 * pad - 4 * small,
              small, detail, INK);
        label(&p, x + pad + 2 * small, dy + 11 * small, w - 2 * pad - 4 * small,
              small, note, MUTED);
    }
    label(&p, x + pad, y + h - 10 * s, w - 2 * pad, s, footer, MUTED);
}

void rgds_menu_draw(RgdsMenuRect rect, void *ctx, int width, int height,
                    const char *title, const char *const *rows, int row_count,
                    int selected, const char *footer)
{
    rgds_menu_draw_details(rect, ctx, width, height, title, rows, row_count,
                           selected, footer, NULL, NULL);
}

void rgds_menu_hud(RgdsMenuRect rect, void *ctx, int width, int height,
                   const char *text)
{
    if (!rect || !text || !*text || width < 20 || height < 15)
        return;

    const struct Panel p = {rect, ctx, width, height};
    const int s = max_i(1, scale_for(width, height) - 1);
    const int n = label_length(text, (width - 8 * s) / (6 * s));
    if (n <= 0)
        return;
    const int w = (6 * n + 4) * s;
    box(&p, 2 * s, 2 * s, w, 11 * s, SHADOW);
    box(&p, 2 * s, 2 * s, s, 11 * s, ACCENT);
    label(&p, 4 * s, 4 * s, 6 * n * s, s, text, INK);
}

void rgds_menu_dashboard(RgdsMenuRect rect,void *ctx,int full,int companion,
    const char *const *status,unsigned status_count,
    const char *const *metrics,unsigned metric_count,
    const float *history,unsigned history_count,float target_ms)
{
    if(!rect)return;
    const struct Panel p={rect,ctx,320,full?240:120};
    box(&p,0,0,p.w,p.h,PANEL);
    box(&p,0,0,p.w,3,ACCENT);
    box(&p,8,6,p.w-16,p.h-12,ROW);
    label(&p,14,10,292,2,companion?"SUPER MARIO 64":"PERFORMANCE",INK);
    if(companion){
        for(unsigned i=0;i<status_count&&i<5;i++){
            const int y=30+(int)i*(metric_count?15:34);
            const int scale=metric_count||label_length(status[i],25)>24?1:2;
            label(&p,14,y,292,scale,status[i],i==0?INK:MUTED);
        }
    }
    if(metric_count){
        const int y=companion?120:full?39:28;
        const int pitch=companion?11:full?22:11;
        if(companion)label(&p,14,109,292,1,"PERFORMANCE / FRAME PACING",ACCENT);
        for(unsigned i=0;i<metric_count&&i<6;i++)
            label(&p,14,y+(int)i*pitch,292,1,metrics[i],i==0?INK:MUTED);
        if(history&&history_count&&target_ms>0){
            const int gy=full?190:97,gh=full?34:16,gx=14;
            const unsigned n=history_count>48?48:history_count;
            box(&p,gx,gy,292,gh,SHADOW);
            for(unsigned i=0;i<n;i++){
                float v=history[history_count-n+i];
                if(!(v>=0))continue;
                float ratio=v/target_ms;
                int bh=ratio>=2?gh:(int)(ratio*(float)gh/2.0f+0.5f);
                if(bh<1)bh=1;
                unsigned color=ratio>1.5f?0xf47777:ratio>1.1f?0xf5c66a:0x7ccda3;
                box(&p,gx+(int)i*6,gy+gh-bh,4,bh,color);
            }
            box(&p,gx,gy+gh/2,292,1,OUTLINE);
        }
    }
    if(full)label(&p,14,230,292,1,"F+START  PORT MENU",MUTED);
}
