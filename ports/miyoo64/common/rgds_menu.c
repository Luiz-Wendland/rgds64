#define _POSIX_C_SOURCE 200809L
#include "rgds_menu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHORD (RGDS_F|RGDS_START)

void rgds_menu_init(RgdsMenu *m, const char *path, unsigned normal_fps,
    unsigned smooth_fps, unsigned override_fps)
{
    *m = (RgdsMenu){.fps=smooth_fps, .preferred_fps=smooth_fps, .normal_fps=normal_fps,
                   .smooth_fps=smooth_fps, .settings_path=path, .video={.strength=1}};
    FILE *f = path ? fopen(path, "r") : NULL;
    if (f) {
        char line[64];
        unsigned fps, hud, res = 0, integer = 0, linear = 0, effect = 0, strength = 1;
        char extra;
        /* Accept exactly one complete record; migrate the old two-field format. */
        if (fgets(line, sizeof line, f) && strchr(line, '\n') && fgetc(f) == EOF) {
            bool valid = sscanf(line, "RGDSM3 %3u %1u %1u %1u %1u %1u %1u %c",
                &fps, &hud, &res, &integer, &linear, &effect, &strength, &extra) == 7;
            if (!valid) {
                effect = 0; strength = 1;
                valid = sscanf(line, "RGDSM2 %3u %1u %1u %1u %1u %c",
                    &fps, &hud, &res, &integer, &linear, &extra) == 5;
            }
            if (!valid) {
                res = integer = linear = 0;
                valid = sscanf(line, "RGDSM1 %3u %1u %c", &fps, &hud, &extra) == 2;
            }
            if (valid && hud <= 1 && res < RGDS_RES_COUNT && integer <= 1 && linear <= 1 &&
                effect < RGDS_FX_COUNT && strength < RGDS_FX_STRENGTHS &&
                (fps == normal_fps || fps == smooth_fps)) {
                m->fps = m->preferred_fps = fps;
                m->hud = hud != 0;
                m->video = (RgdsVideoSettings){res, integer != 0, linear != 0, effect, strength};
            }
        }
        fclose(f);
    }
    if (override_fps && (override_fps == normal_fps || override_fps == smooth_fps))
        m->fps = override_fps;
}

bool rgds_menu_store(const RgdsMenu *m)
{
    const char *path = m->settings_path;
    char tmp[512];
    if (!path)
        return false;
    int len = snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
    if (len < 0 || (size_t)len >= sizeof tmp)
        return false;
    int fd = mkstemp(tmp);
    if (fd < 0)
        return false;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        unlink(tmp);
        return false;
    }
    bool ok = fprintf(f, "RGDSM3 %u %u %u %u %u %u %u\n", m->preferred_fps,
              (unsigned)m->hud, m->video.resolution, (unsigned)m->video.integer_scale,
              (unsigned)m->video.linear_output, m->video.postfx, m->video.strength) > 0 &&
              fflush(f) == 0 && fsync(fd) == 0;
    if (fclose(f) != 0)
        ok = false;
    if (ok)
        ok = rename(tmp, path) == 0;
    if (!ok)
        unlink(tmp);
    return ok;
}

static void close_menu(RgdsMenu *m)
{
    for (unsigned i=0; i<RGDS_MENU_SOURCES; i++)
        m->release[i] |= m->held[i];
    m->page = RGDS_CLOSED;
}

unsigned rgds_menu_input(RgdsMenu *m, unsigned source, uint16_t held)
{
    if (source >= RGDS_MENU_SOURCES)
        return 0;
    const uint16_t previous = m->held[source];
    uint16_t down = held & ~previous & ~m->release[source];
    if (held & RGDS_F)
        down &= ~RGDS_START; /* partial chord is never a menu confirmation */
    m->held[source] = held;
    const uint16_t latch = (held & CHORD) && (m->release[source] & CHORD) == CHORD ? CHORD : 0;
    m->release[source] &= held | latch;
    const bool chord = (held & CHORD) == CHORD && (previous & CHORD) != CHORD &&
                       !(m->release[source] & CHORD);
    if (chord || (down & RGDS_MENU)) {
        m->release[source] |= held;
        if (m->page == RGDS_CLOSED) {
            m->page = RGDS_MAIN;
            m->selected = RGDS_RESUME;
        } else {
            close_menu(m);
        }
        return 0;
    }
    if (m->page == RGDS_CLOSED)
        return 0;
    if (down & RGDS_BACK) {
        if (m->page == RGDS_MAIN)
            close_menu(m);
        else {
            m->selected = m->page == RGDS_CONTROLS ? RGDS_HELP :
                          m->page == RGDS_GRAPHICS_PAGE ? RGDS_GRAPHICS : RGDS_QUIT;
            m->page = RGDS_MAIN;
        }
        return 0;
    }
    if (m->page == RGDS_CONTROLS)
        return 0;
    unsigned rows = m->page == RGDS_CONFIRM_EXIT ? 2 :
                    m->page == RGDS_GRAPHICS_PAGE ? 6 : RGDS_ROWS;
    if (down & RGDS_UP) {
        m->selected = (m->selected + rows - 1) % rows;
        if (m->page == RGDS_MAIN && !m->video_enabled && m->selected == RGDS_GRAPHICS)
            m->selected = RGDS_HELP;
    }
    if (down & RGDS_DOWN) {
        m->selected = (m->selected + 1) % rows;
        if (m->page == RGDS_MAIN && !m->video_enabled && m->selected == RGDS_GRAPHICS)
            m->selected = RGDS_QUIT;
    }
    if (m->page == RGDS_GRAPHICS_PAGE) {
        if (!(down & (RGDS_OK|RGDS_START|RGDS_LEFT|RGDS_RIGHT)))
            return 0;
        switch (m->selected) {
        case 0:
            m->video.resolution = (m->video.resolution + RGDS_RES_COUNT +
                ((down & RGDS_LEFT) ? -1 : 1)) % RGDS_RES_COUNT;
            break;
        case 1: m->video.integer_scale = !m->video.integer_scale; break;
        case 2: m->video.linear_output = !m->video.linear_output; break;
        case 3:
            m->video.postfx = (m->video.postfx +
                ((down & RGDS_LEFT) ? RGDS_FX_COUNT - 1 : 1)) % RGDS_FX_COUNT;
            break;
        case 4:
            m->video.strength = (m->video.strength +
                ((down & RGDS_LEFT) ? RGDS_FX_STRENGTHS - 1 : 1)) % RGDS_FX_STRENGTHS;
            break;
        case 5:
            m->video = (RgdsVideoSettings){.strength=1};
            break;
        }
        return RGDS_CHANGED;
    }
    if (m->page == RGDS_CONFIRM_EXIT) {
        if (down & (RGDS_LEFT|RGDS_RIGHT))
            m->selected ^= 1;
        if (down & (RGDS_OK|RGDS_START)) {
            if (m->selected)
                return RGDS_EXIT;
            m->page = RGDS_MAIN;
            m->selected = RGDS_QUIT;
        }
        return 0;
    }
    bool select = down & (RGDS_OK|RGDS_START);
    bool adjust = select || (down & (RGDS_LEFT|RGDS_RIGHT));
    switch (m->selected) {
    case RGDS_RESUME: if (select) close_menu(m); break;
    case RGDS_FPS:
        if (adjust && m->normal_fps != m->smooth_fps) {
            m->fps = m->preferred_fps =
                m->fps == m->smooth_fps ? m->normal_fps : m->smooth_fps;
            return RGDS_CHANGED;
        }
        break;
    case RGDS_HUD:
        if (adjust) {
            m->hud = !m->hud;
            return RGDS_CHANGED;
        }
        break;
    case RGDS_HELP: if (select) m->page = RGDS_CONTROLS; break;
    case RGDS_GRAPHICS:
        if (select && m->video_enabled) {
            m->page = RGDS_GRAPHICS_PAGE;
            m->selected = 0;
        }
        break;
    case RGDS_QUIT:
        if (select) {
            m->page = RGDS_CONFIRM_EXIT;
            m->selected = 0;
        }
        break;
    }
    return 0;
}

uint16_t rgds_menu_blocked(const RgdsMenu *m, unsigned source)
{
    if (source >= RGDS_MENU_SOURCES)
        return 0;
    return m->page == RGDS_CLOSED ? m->release[source] : UINT16_MAX;
}
