/* SPDX-License-Identifier: MIT
 * Drawing and layout from cacuracaptors/oot-miyoomini, copyright 2026
 * cacuracaptors, commit 2a7f3799fc56d76db6587f0770b2585de25bf8a5.
 * See rgds_oot_skin.NOTICE.md. Platform glue and options are separate.
 */
#include "rgds_oot_skin.h"
#include "rgds_oot_font.h"
#include "rgds_oot_footer_font.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W RGDS_OOT_W
#define H RGDS_OOT_H
static uint32_t *g_page;
static int g_clipX0, g_clipX1 = W, g_clipY0, g_clipY1 = H;
static const int g_pgW = W, g_pgH = H;
static double g_selAt, g_now, g_wakeAt;
static int g_anim, g_tabScroll;
static double miyoo_now_ms(void) { return g_now; }

typedef struct {
    uint32_t bg; int bgA;            /* tela inteira por baixo do menu (sobre o jogo escurecido) */
    uint32_t card; int cardA;        /* cartao da lista */
    uint32_t text, dim;              /* nomes e valores na lista */
    uint32_t help; int helpA;        /* cartao da descricao */
    uint32_t helpText;
    uint32_t accent;                 /* destaques (setas, barra de rolagem, botao ligado) */
    uint32_t sel, selText, selDim;   /* linha escolhida */
    uint32_t tabOn, tabOnText, tabOff; int tabOffA; uint32_t tabOffText;
    uint32_t swOn, swOff, knob;      /* chave liga/desliga */
    uint32_t track, fill;            /* barras */
    uint32_t status, warn;           /* avisos no rodape / "A de novo" */
    int shadowA;                     /* sombra dos cartoes */
    uint32_t foot, chipBg, chipText; /* dicas do rodape */
    uint32_t toastBg, toastText;
} MenuTheme;

static const MenuTheme k_themes[4] = {
    { /* verde escuro e dourado */
      0x06140Cu, 150, 0x10301Cu, 238, 0xF2F0DCu, 0x9CB496u, 0x0A2214u, 242, 0xD6E4CCu, 0xE6C25Au,
      0x2C6A36u, 0xFFFFFFu, 0xD6E4CCu, 0xE6C25Au, 0x10200Fu, 0xFFFFFFu, 28, 0xD6E4CCu,
      0xE6C25Au, 0x3A4A3Eu, 0xFFFFFFu, 0x284A32u, 0xE6C25Au, 0xFFE680u, 0xFFB060u, 70,
      0x9CB496u, 0x284A32u, 0xF2F0DCu, 0x10301Cu, 0xF2F0DCu },
    { /* claro: verde-limao, branco e azul-marinho */
      0x86C23Cu, 240, 0xFFFFFFu, 252, 0x1D3B4Cu, 0x6B7F8Au, 0xFFFFFFu, 252, 0x1D3B4Cu, 0x7DBE3Au,
      0x2C6A36u, 0xFFFFFFu, 0xD6E4CCu, 0xFFFFFFu, 0x1D3B4Cu, 0xFFFFFFu, 70, 0xFFFFFFu,
      0x7DBE3Au, 0xC9D3CFu, 0xFFFFFFu, 0xDDE6E2u, 0x7DBE3Au, 0xFFFFFFu, 0xF08A3Cu, 55,
      0x1D3B4Cu, 0xFFFFFFu, 0x1D3B4Cu, 0xFFFFFFu, 0x1D3B4Cu },
    { /* verde escuro e dourado */
      0x190809u, 150, 0x35171Bu, 238, 0xF2F0DCu, 0xD1A5A5u, 0x291014u, 242, 0xF4D5CEu, 0xFC6B62u,
      0x9C252Du, 0xFFFFFFu, 0xF4D5CEu, 0xFC6B62u, 0x2D0B0Fu, 0xFFFFFFu, 28, 0xF4D5CEu,
      0xFC6B62u, 0x63383Cu, 0xFFFFFFu, 0x59282Eu, 0xFC6B62u, 0xFFB4A4u, 0xFFB060u, 70,
      0xD1A5A5u, 0x59282Eu, 0xF2F0DCu, 0x35171Bu, 0xF2F0DCu },
    { /* claro: verde-limao, branco e azul-marinho */
      0xDC4743u, 240, 0xFFFFFFu, 252, 0x521E26u, 0x916A6Du, 0xFFFFFFu, 252, 0x521E26u, 0xC92A34u,
      0xA62531u, 0xFFFFFFu, 0xFFE7E3u, 0xFFFFFFu, 0x521E26u, 0xFFFFFFu, 70, 0xFFFFFFu,
      0xC92A34u, 0xE5C8CBu, 0xFFFFFFu, 0xF6DBDEu, 0xC92A34u, 0xFFFFFFu, 0xF08A3Cu, 55,
      0x521E26u, 0xFFFFFFu, 0x521E26u, 0xFFFFFFu, 0x521E26u },
};
static const MenuTheme* g_th = &k_themes[0];
#define TH(f) (g_th->f)
static inline uint32_t* px_ptr(int x, int y) {
    return &g_page[(size_t)y * g_pgW + x]; /* BananaOS: upright canvas. */
}

static inline void px(int x, int y, uint32_t c) {
    if ((unsigned)x < (unsigned)g_pgW && (unsigned)y < (unsigned)g_pgH) {
        *px_ptr(x, y) = c;
    }
}

/* mistura c com o que ja esta no pixel (a = 0..255) */
static inline void px_a(int x, int y, uint32_t c, int a) {
    if ((unsigned)x < (unsigned)g_pgW && (unsigned)y < (unsigned)g_pgH && a > 0) {
        uint32_t* d = px_ptr(x, y);
        if (a >= 255) {
            *d = c;
        } else {
            const uint32_t o = *d;
            const int r = (int)((o >> 16) & 255) + ((((int)((c >> 16) & 255) - (int)((o >> 16) & 255)) * a) >> 8);
            const int g = (int)((o >> 8) & 255) + ((((int)((c >> 8) & 255) - (int)((o >> 8) & 255)) * a) >> 8);
            const int b = (int)(o & 255) + ((((int)(c & 255) - (int)(o & 255)) * a) >> 8);
            *d = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
}


static void rect_a(int x0, int y0, int w, int h, uint32_t c, int a) {
    int x, y;
    for (y = y0; y < y0 + h; y++) {
        for (x = x0; x < x0 + w; x++) {
            px_a(x, y, c, a);
        }
    }
}




/* ---- formas suavizadas (cantos redondos, circulos, sombras) ---- */

/* retangulo de cantos redondos (raio r), suavizado nas bordas, com alfa a */
static void rrect(int x0, int y0, int w, int h, int r, uint32_t c, int a) {
    int x, y;
    if (r * 2 > h) {
        r = h / 2;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    for (y = y0; y < y0 + h; y++) {
        for (x = x0; x < x0 + w; x++) {
            int cx = -1, cy = -1;
            if (x < x0 + r) {
                cx = x0 + r;
            } else if (x >= x0 + w - r) {
                cx = x0 + w - r - 1;
            }
            if (y < y0 + r) {
                cy = y0 + r;
            } else if (y >= y0 + h - r) {
                cy = y0 + h - r - 1;
            }
            if (cx >= 0 && cy >= 0) {
                /* canto: cobertura pela distancia ao centro do arco */
                const float dx = (float)(x - cx) + (x < cx ? 0.5f : -0.5f), dy = (float)(y - cy) + (y < cy ? 0.5f : -0.5f);
                const float d = sqrtf(dx * dx + dy * dy), cov = (float)r + 0.5f - d;
                if (cov <= 0.0f) {
                    continue;
                }
                px_a(x, y, c, cov >= 1.0f ? a : (int)((float)a * cov));
            } else {
                px_a(x, y, c, a);
            }
        }
    }
}

static void circle(float cx, float cy, float r, uint32_t c, int a) {
    int x, y;
    for (y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        for (x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            const float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            const float cov = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cov > 0.0f) {
                px_a(x, y, c, cov >= 1.0f ? a : (int)((float)a * cov));
            }
        }
    }
}

/* sombra suave embaixo de um cartao */
static void shadow(int x0, int y0, int w, int h, int r) {
    int k;
    if (TH(shadowA) <= 0) {
        return;
    }
    for (k = 6; k >= 1; k--) {
        rrect(x0 - k + 1, y0 - k + 4, w + 2 * k - 2, h + 2 * k - 2, r + k, 0x000000u, TH(shadowA) / (k + 1));
    }
}

/* seta fina (chevron) suavizada: dir 0 esquerda, 1 direita, 2 cima, 3 baixo */
static void chevron(int cx, int cy, int s, int dir, uint32_t c) {
    int i;
    for (i = -s; i <= s; i++) {
        const float t = (float)(s - (i < 0 ? -i : i)) * 0.6f;
        float x, y;
        switch (dir) {
            case 0: x = cx - t; y = cy + i; break;
            case 1: x = cx + t; y = cy + i; break;
            case 2: x = cx + i; y = cy - t; break;
            default: x = cx + i; y = cy + t; break;
        }
        circle(x, y, 1.3f, c, 255);
    }
}


static int text(int x, int y, const char *s, uint32_t c)
{
    for (; *s; ++s, x += 8) {
        const unsigned char ch = (unsigned char)*s;
        const unsigned char *g = font8x16[(ch >= 32 && ch <= 126 ? ch : '?') - 32];
        for (int gy = 0; gy < 16; ++gy)
            for (int gx = 0; gx < 8; ++gx)
                if (g[gy] & (0x80 >> gx)) px(x + gx, y + gy, c);
    }
    return x;
}
static int miyoo_menu_text_width(const char *s) { return (int)strlen(s) * 8; }
static int sjis_lead(unsigned char ch) { (void)ch; return 0; }
static const unsigned char *jp24(unsigned short code) { (void)code; return NULL; }

static int fm_index(const unsigned char* p, int* len) {
    unsigned int c = p[0];
    *len = 1;
    if ((c == 0xC2 || c == 0xC3) && (p[1] & 0xC0) == 0x80) {
        *len = 2;
        c = ((c & 0x1F) << 6) | (p[1] & 0x3F);
        return c >= 0xA0 ? 95 + (int)(c - 0xA0) : '?' - 32;
    }
    if (c < 32 || c > 126) {
        c = '?';
    }
    return (int)c - 32;
}

/* largura de uma letra grande e bytes dela */
static int big_char(const unsigned char* p, int* w) {
    int len;
    if (sjis_lead(*p) && p[1]) {
        *w = 24;
        return 2;
    }
    *w = k_fm_w[fm_index(p, &len)];
    return len;
}

static int big_width(const char* s) {
    const unsigned char* p = (const unsigned char*)s;
    int w = 0, cw;
    while (*p) {
        p += big_char(p, &cw);
        w += cw;
    }
    return w;
}

/* texto grande suavizado (so entre g_clipX0 e g_clipX1); devolve o x do fim */
static int big(int x, int y, const char* s, uint32_t c) {
    const unsigned char* p = (const unsigned char*)s;
    while (*p) {
        int gx, gy, cw;
        if (sjis_lead(*p) && p[1]) {
            const unsigned char* g = jp24((unsigned short)(p[0] << 8 | p[1]));
            if (g != NULL && x + 24 > g_clipX0 && x < g_clipX1) {
                for (gy = 0; gy < 24; gy++) {
                    if (y + 1 + gy < g_clipY0 || y + 1 + gy >= g_clipY1) {
                        continue;
                    }
                    for (gx = 0; gx < 24; gx++) {
                        if (x + gx >= g_clipX0 && x + gx < g_clipX1) {
                            px_a(x + gx, y + 1 + gy, c, g[gy * 24 + gx]);
                        }
                    }
                }
            }
            x += 24;
            p += 2;
        } else {
            int len;
            const int i = fm_index(p, &len);
            const unsigned char* g = k_fm_px + k_fm_off[i];
            cw = k_fm_w[i];
            if (x + cw > g_clipX0 && x < g_clipX1) {
                for (gy = 0; gy < FM_H; gy++) {
                    if (y + gy < g_clipY0 || y + gy >= g_clipY1) {
                        continue;
                    }
                    for (gx = 0; gx < cw; gx++) {
                        if (x + gx >= g_clipX0 && x + gx < g_clipX1) {
                            px_a(x + gx, y + gy, c, g[gy * cw + gx]);
                        }
                    }
                }
            }
            x += cw;
            p += len;
        }
    }
    return x;
}

static void big_right(int xr, int y, const char* s, uint32_t c) {
    big(xr - big_width(s), y, s, c);
}

/* texto grande que nao cabe entre x0 e x1: cortado; com 'roll', rola devagar (espera 1 s, anda, espera, volta) */
static void big_fit(int x0, int x1, int y, const char* s, uint32_t c, int roll) {
    const int w = big_width(s), room = x1 - x0;
    int off = 0;
    g_clipX0 = x0;
    g_clipX1 = x1;
    if (w > room && roll) {
        const double speed = 0.05; /* pixels por ms (50 por segundo) */
        const double over = (double)(w - room), period = 1200.0 + over / speed + 1200.0;
        const double t = fmod(miyoo_now_ms() - g_selAt, period);
        off = t < 1200.0 ? 0 : (int)fmin(over, (t - 1200.0) * speed);
        g_anim = 1;
    }
    big(x0 - off, y, s, c);
    g_clipX0 = 0;
    g_clipX1 = W;
}
/* a descricao em linhas pela largura (nos espacos; o japones, em qualquer letra); devolve quantas */
#define HELP_MAXL 16
static int help_split(const char* s, int maxw, char lines[HELP_MAXL][256]) {
    int n = 0;
    while (*s && n < HELP_MAXL) {
        const unsigned char* p = (const unsigned char*)s;
        const unsigned char* lastSpace = NULL;
        int w = 0, len;
        while (*p) {
            int cw;
            const int cl = big_char(p, &cw);
            if (w + cw > maxw) {
                break;
            }
            if (*p == ' ') {
                lastSpace = p;
            }
            w += cw;
            p += cl;
        }
        if (*p && lastSpace != NULL && lastSpace > (const unsigned char*)s) {
            p = lastSpace;
        }
        len = (int)(p - (const unsigned char*)s);
        if (len <= 0) {
            break;
        }
        if (len > 255) {
            len = 255;
        }
        memcpy(lines[n], s, (size_t)len);
        lines[n][len] = 0;
        n++;
        s += len;
        while (*s == ' ') {
            s++;
        }
    }
    return n;
}

/* ---- tela ---- */

#define TAB_Y 8
#define TAB_H 30
#define LIST_Y 46
#define ROW_H 30
#define LIST_ROWS 9
#define LIST_H (LIST_ROWS * ROW_H + 10)
#define HELP_Y (LIST_Y + LIST_H + 6)
#define HELP_LINES 4
#define HELP_LH 26
#define HELP_H (HELP_LINES * HELP_LH + 10)
#define FOOT_Y (HELP_Y + HELP_H + 4)
#define VAL_X1 (W - 34) /* fim da coluna dos valores (a barra de rolagem fica depois) */
static void draw_tabs(const RgdsOotMenu *m) {
    int x, i, wsum = 0, ws[RGDS_OOT_TABS];
    const int g_tab = m->tab;
    const int left = 30, right = W - 30;
    for (i = 0; i < (int)m->tab_count; i++) {
        ws[i] = big_width(m->tabs[i].label) + 28;
        wsum += ws[i] + 6;
    }
    /* as abas que cabem a partir de g_tabScroll; a escolhida sempre visivel */
    if (g_tab < g_tabScroll) {
        g_tabScroll = g_tab;
    }
    for (;;) {
        int w = 0;
        for (i = g_tabScroll; i <= g_tab; i++) {
            w += ws[i] + 6;
        }
        if (w <= right - left || g_tabScroll >= g_tab) {
            break;
        }
        g_tabScroll++;
    }
    if (wsum <= right - left) {
        g_tabScroll = 0;
    }
    x = left;
    for (i = g_tabScroll; i < (int)m->tab_count; i++) {
        const char* name = m->tabs[i].label;
        if (x + ws[i] > right) {
            break;
        }
        if (i == g_tab) {
            shadow(x, TAB_Y, ws[i], TAB_H, TAB_H / 2);
            rrect(x, TAB_Y, ws[i], TAB_H, TAB_H / 2, TH(tabOn), 255);
            big(x + 14, TAB_Y + 2, name, TH(tabOnText));
        } else {
            rrect(x, TAB_Y, ws[i], TAB_H, TAB_H / 2, TH(tabOff), TH(tabOffA));
            big(x + 14, TAB_Y + 2, name, TH(tabOffText));
        }
        x += ws[i] + 6;
    }
    if (g_tabScroll > 0) {
        chevron(14, TAB_Y + TAB_H / 2, 7, 0, TH(tabOffText));
    }
    if (i < (int)m->tab_count) {
        chevron(W - 14, TAB_Y + TAB_H / 2, 7, 1, TH(tabOffText));
    }
}

static void draw_scrollbar(int top, int n) {
    const int x = W - 22, y0 = LIST_Y + 10, h = LIST_H - 20;
    int th, ty;
    if (n <= LIST_ROWS) {
        return;
    }
    rrect(x, y0, 5, h, 2, TH(track), 255);
    th = h * LIST_ROWS / n;
    if (th < 18) {
        th = 18;
    }
    ty = y0 + (h - th) * top / (n - LIST_ROWS);
    rrect(x, ty, 5, th, 2, TH(accent), 255);
}

#define HELP_GROW_MS 1000.0
#define HELP_GROW_ANIM_MS 320.0
static int g_helpState;
static void draw_help(const char* s) {
    static char lines[HELP_MAXL][256];
    const int n = help_split(s, W - 64, lines);
    int i, shown = n < HELP_LINES ? n : HELP_LINES, y0 = HELP_Y;
    if (n > HELP_LINES) {
        const double t = miyoo_now_ms() - g_selAt;
        g_helpState = 3;
        if (t < HELP_GROW_MS) {
            g_helpState = 1;
            g_wakeAt = g_selAt + HELP_GROW_MS; /* (so redesenha na hora de crescer) */
            chevron(W - 28, HELP_Y + HELP_H - 14, 6, 3, TH(accent));
        } else {
            /* cresce para cima (animado), o fundo do cartao no mesmo lugar */
            /* (o texto sobe junto com a borda de cima; as linhas de baixo aparecem aos poucos pela borda de baixo, que
             * fica parada: as letras sao cortadas na altura do cartao) */
            int full = n * HELP_LH + 10, h = full;
            const float k = (float)((t - HELP_GROW_MS) / HELP_GROW_ANIM_MS);
            if (full > HELP_Y + HELP_H - LIST_Y) {
                full = HELP_Y + HELP_H - LIST_Y;
            }
            h = full;
            if (k < 1.0f) {
                const float e = 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k); /* (sai rapido e freia no fim) */
                g_anim = 1;
                g_helpState = 2;
                h = HELP_H + (int)((float)(full - HELP_H) * e + 0.5f);
            }
            y0 = HELP_Y + HELP_H - h;
            shadow(10, y0, W - 20, h, 14);
            rrect(10, y0, W - 20, h, 14, TH(help), 255);
            shown = n;
            g_clipY0 = y0 + 2;
            g_clipY1 = HELP_Y + HELP_H - 2;
        }
    }
    for (i = 0; i < shown; i++) {
        big(24, y0 + 6 + i * HELP_LH, lines[i], TH(helpText));
    }
    g_clipY0 = 0;
    g_clipY1 = H;
}

/* dica do rodape: uma "tecla" (pilula com o nome do botao) e o que ela faz; devolve o x do fim */
static int key_hint(int x, const char* key, const char* what) {
    const int kw = miyoo_menu_text_width(key) + 12;
    rrect(x, FOOT_Y + 2, kw, 20, 6, TH(chipBg), 255);
    text(x + 6, FOOT_Y + 4, key, TH(chipText));
    x += kw + 6;
    x = text(x, FOOT_Y + 4, what, TH(foot));
    return x + 16;
}


static void draw_footer(void)
{
    int x = key_hint(16, "L1 R1", "tab");
    x = key_hint(x, "Up Down", "choose");
    x = key_hint(x, "A", "change");
    key_hint(x, "B", "close");
}

static int draw_value(const RgdsOotRow *row, int y, bool selected, bool armed)
{
    const int cy = y + 13;
    int x0;
    if (row->kind == RGDS_OOT_ACTION) {
        if (armed) {
            const char *t = "A again to confirm";
            x0 = VAL_X1 - big_width(t);
            big(x0, y, t, TH(warn));
            return x0;
        }
        circle((float)(VAL_X1 - 13), (float)cy, 12.0f, selected ? TH(accent) : TH(track), 255);
        big(VAL_X1 - 13 - big_width("A") / 2, y, "A", selected ? 0xFFFFFFu : TH(dim));
        return VAL_X1 - 26;
    }
    if (row->kind == RGDS_OOT_SWITCH) {
        const int sw = 48, sh = 26;
        const int v = *row->value;
        x0 = VAL_X1 - sw;
        rrect(x0, cy - sh / 2, sw, sh, sh / 2, v ? TH(swOn) : TH(swOff), 255);
        shadow(v ? x0 + sw - sh + 3 : x0 + 3, cy - sh / 2 + 3, sh - 6, sh - 6, (sh - 6) / 2);
        circle((float)(v ? x0 + sw - sh / 2 : x0 + sh / 2), (float)cy, (float)(sh / 2 - 3), TH(knob), 255);
        return x0;
    }
    if (row->kind == RGDS_OOT_CHOICE) {
        const int v = *row->value;
        const char *nm = row->choices[v >= 0 && v <= row->max ? v : 0];
        const int pw = big_width(nm) + 44;
        x0 = VAL_X1 - pw;
        rrect(x0, cy - 13, pw, 26, 13, selected ? 0xFFFFFFu : TH(track), selected ? 40 : 255);
        chevron(x0 + 12, cy, 5, 0, selected ? TH(accent) : TH(dim));
        big(x0 + 22, y, nm, selected ? TH(selText) : TH(text));
        chevron(VAL_X1 - 12, cy, 5, 1, selected ? TH(accent) : TH(dim));
        return x0;
    }
    if (row->kind == RGDS_OOT_SLIDER) {
        const int bw = 104, bx = VAL_X1 - 60 - bw;
        const int v = *row->value, fill = row->max ? (int)((int64_t)v * bw / row->max) : 0;
        char buf[32];
        rrect(bx, cy - 3, bw, 6, 3, selected ? 0xFFFFFFu : TH(track), selected ? 60 : 255);
        if (fill > 0) rrect(bx, cy - 3, fill, 6, 3, TH(fill), 255);
        circle((float)(bx + fill), (float)cy, 7.0f, selected ? TH(knob) : TH(fill), 255);
        snprintf(buf, sizeof buf, "%d", v);
        big_right(VAL_X1, y, buf, selected ? TH(selText) : TH(text));
        return bx - 8;
    }
    return VAL_X1;
}

static bool is_slots(const RgdsOotTab *tab) { return tab->slots != RGDS_OOT_NO_SLOTS; }

void rgds_oot_skin_open(RgdsOotMenu *m, double now)
{
    m->selected_at = now;
    m->armed = false;
    m->dirty = true;
}

int rgds_oot_skin_key(RgdsOotMenu *m, enum RgdsOotKey key, double now)
{
    if (!m || !m->tab_count || m->tab_count > RGDS_OOT_TABS || m->tab >= m->tab_count)
        return 0;
    const RgdsOotTab *t = &m->tabs[m->tab];
    const int n = is_slots(t) ? 10 : (int)t->count;
    int *const sel = &m->selected[m->tab];
    m->dirty = true;
    m->selected_at = now;
    if (key != RGDS_OOT_OK) m->armed = false;
    if (key == RGDS_OOT_PREV || key == RGDS_OOT_NEXT) {
        m->tab = (m->tab + m->tab_count + (key == RGDS_OOT_PREV ? -1 : 1)) % m->tab_count;
        return 0;
    }
    if (key == RGDS_OOT_CLOSE) return RGDS_OOT_CLOSED;
    if (n <= 0) return 0;
    if (*sel < 0 || *sel >= n) *sel = 0;
    if (key == RGDS_OOT_UP || key == RGDS_OOT_DOWN) {
        for (int i = 0; i < n; ++i) {
            *sel = (*sel + n + (key == RGDS_OOT_UP ? -1 : 1)) % n;
            if (is_slots(t) || t->rows[*sel].kind != RGDS_OOT_HEADER) break;
        }
        return 0;
    }
    if (is_slots(t)) return 0; /* No state backend in this bring-up. */
    const RgdsOotRow *const row = &t->rows[*sel];
    if (row->kind == RGDS_OOT_ACTION && key == RGDS_OOT_OK) {
        if (m->armed && now < m->armed_until) {
            m->armed = false;
            return row->action;
        }
        m->armed = true;
        m->armed_until = now + 4000.0;
    }
    if (row->kind != RGDS_OOT_SWITCH && row->kind != RGDS_OOT_CHOICE && row->kind != RGDS_OOT_SLIDER)
        return 0;
    if (key == RGDS_OOT_OK || key == RGDS_OOT_LEFT || key == RGDS_OOT_RIGHT) {
        int *v = row->value;
        if (row->kind == RGDS_OOT_SWITCH) *v = !*v;
        else if (row->kind == RGDS_OOT_SLIDER) {
            const int next = *v + (key == RGDS_OOT_LEFT ? -1 : 1);
            *v = next < 0 ? 0 : next > row->max ? row->max : next;
        } else *v = (*v + row->max + 1 + (key == RGDS_OOT_LEFT ? -1 : 1)) % (row->max + 1);
        return RGDS_OOT_CHANGED;
    }
    return 0;
}

int rgds_oot_skin_touch(RgdsOotMenu *m,int x,int y,double now)
{
    if (!m || !m->tabs || !m->tab_count || m->tab_count>RGDS_OOT_TABS || m->tab>=m->tab_count ||
        x<0 || x>=W || y<0 || y>=H) return 0;
    if (y>=TAB_Y && y<TAB_Y+TAB_H) {
        int left=30;
        const int start=m->tab_scroll>=0 && m->tab_scroll<(int)m->tab_count?m->tab_scroll:0;
        for (int i=start;i<(int)m->tab_count;++i) {
            const int width=big_width(m->tabs[i].label)+28;
            if (left+width>W-30) break;
            if (x>=left && x<left+width) {
                m->tab=(unsigned)i; m->armed=false; m->dirty=true; m->selected_at=now;
                return 0;
            }
            left+=width+6;
        }
        return 0;
    }
    if (x<18 || x>=W-30 || y<LIST_Y+5 || y>=LIST_Y+5+LIST_ROWS*ROW_H) return 0;
    const RgdsOotTab *t=&m->tabs[m->tab];
    if (is_slots(t)) return 0;
    const int row=m->top[m->tab]+(y-LIST_Y-5)/ROW_H;
    if (row<0 || row>=(int)t->count || t->rows[row].kind==RGDS_OOT_HEADER) return 0;
    if (m->selected[m->tab]!=row) m->armed=false;
    m->selected[m->tab]=row;
    return rgds_oot_skin_key(m,RGDS_OOT_OK,now);
}

bool rgds_oot_skin_dirty(const RgdsOotMenu *m, double now)
{
    return m->dirty || m->animate || (m->wake_at > 0 && now >= m->wake_at);
}

void rgds_oot_skin_draw(RgdsOotMenu *m, uint32_t *page, double now)
{
    if (!m || !page || !m->tab_count || m->tab_count > RGDS_OOT_TABS ||
        m->tab >= m->tab_count) return;
    m->dirty = false;
    g_anim = g_helpState = 0;
    g_wakeAt = 0;
    g_selAt = m->selected_at;
    g_now = now;
    g_page = page;
    g_tabScroll = m->tab_scroll;
    g_th = &k_themes[(m->red ? 2 : 0) + (m->light ? 1 : 0)];
    const RgdsOotTab *t = &m->tabs[m->tab];
    const int n = is_slots(t) ? 10 : (int)t->count;
    int *const sel = &m->selected[m->tab], *const top = &m->top[m->tab];
    if (*sel < 0 || *sel >= n) *sel = 0;
    if (n > 0 && !is_slots(t) && t->rows[*sel].kind == RGDS_OOT_HEADER) {
        while (*sel + 1 < n && t->rows[*sel].kind == RGDS_OOT_HEADER) ++*sel;
    }
    if (*sel < *top) *top = *sel;
    else if (*sel >= *top + LIST_ROWS) *top = *sel - LIST_ROWS + 1;
    if (*top > n - LIST_ROWS) *top = n > LIST_ROWS ? n - LIST_ROWS : 0;
    rect_a(0, 0, W, H, TH(bg), TH(bgA));
    shadow(10, LIST_Y, W - 20, LIST_H, 14);
    rrect(10, LIST_Y, W - 20, LIST_H, 14, TH(card), TH(cardA));
    shadow(10, HELP_Y, W - 20, HELP_H, 14);
    rrect(10, HELP_Y, W - 20, HELP_H, 14, TH(help), TH(helpA));
    draw_tabs(m);
    m->tab_scroll = g_tabScroll;
    for (int i = 0; i < LIST_ROWS && *top + i < n; ++i) {
        const int pos = *top + i, y = LIST_Y + 5 + i * ROW_H;
        const bool picked = pos == *sel;
        if (is_slots(t)) {
            char label[32];
            if (picked) rrect(18, y, 336 - 18, ROW_H - 2, 10, TH(sel), 255);
            snprintf(label, sizeof label, "State %2d", pos + 1);
            big(30, y + 1, label, picked ? TH(selText) : TH(text));
            big(170, y + 1, "(empty)", picked ? TH(selDim) : TH(dim));
            continue;
        }
        const RgdsOotRow *row = &t->rows[pos];
        if (picked) {
            rrect(18, y, W - 48, ROW_H - 2, 10, TH(sel), 255);
            rrect(22, y + 7, 4, ROW_H - 16, 2, TH(accent), 255);
        }
        if (row->kind == RGDS_OOT_HEADER) {
            const int tw = big_width(row->label);
            big(34, y + 1, row->label, TH(accent));
            if (34 + tw + 12 < VAL_X1)
                rrect(34 + tw + 12, y + ROW_H / 2 - 1, VAL_X1 - (34 + tw + 12), 2, 1, TH(accent), 255);
        } else {
            const bool armed = picked && m->armed && now < m->armed_until;
            if (armed) g_wakeAt = m->armed_until;
            const int vx = draw_value(row, y + 1, picked, armed);
            big_fit(34, vx - 14, y + 1, row->label, picked ? TH(selText) : TH(text), picked);
        }
    }
    draw_scrollbar(*top, n);
    if (is_slots(t)) {
        const int x = 350, y = LIST_Y + (LIST_H - 192) / 2;
        shadow(x, y, 256, 192, 12);
        rrect(x, y, 256, 192, 12, TH(track), 255);
        big(x + 128 - big_width("no picture") / 2, y + 96 - 13, "no picture", TH(dim));
        draw_help(t->help ? t->help : "Save states are not available in this port.");
    } else if (n) {
        draw_help(t->rows[*sel].help ? t->rows[*sel].help : "");
    } else if (t->help) {
        draw_help(t->help);
    }
    draw_footer();
    m->animate = g_anim;
    m->wake_at = g_wakeAt;
}
