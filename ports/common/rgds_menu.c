#define _POSIX_C_SOURCE 200809L
#include "rgds_menu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHORD (RGDS_F|RGDS_START)

static int mode_index(const RgdsMenu *m,unsigned fps)
{
    for(unsigned i=0;i<m->fps_count;i++)
        if(m->fps_modes[i]==fps)return (int)i;
    return -1;
}

bool rgds_menu_init_modes(RgdsMenu *m,const char *path,const unsigned *modes,
                         unsigned count,unsigned default_fps,unsigned override_fps)
{
    if(!m||!modes||!count||count>3)return false;
    RgdsMenu next={.fps_count=count,.settings_path=path};
    for(unsigned i=0;i<count;i++){
        if(!modes[i]||modes[i]>999||(i&&modes[i]<=modes[i-1]))return false;
        next.fps_modes[i]=modes[i];
    }
    if(mode_index(&next,default_fps)<0)return false;
    next.normal_fps=modes[0];next.smooth_fps=modes[count-1];
    next.fps=next.preferred_fps=default_fps;
    FILE *f=path?fopen(path,"r"):NULL;
    if(f){
        char line[64],extra;
        unsigned fps,hud;
        if(fgets(line,sizeof line,f)&&sscanf(line,"RGDSM1 %3u %1u %c",&fps,&hud,&extra)==2&&
           hud<=1&&mode_index(&next,fps)>=0){
            next.fps=next.preferred_fps=fps;
            next.hud=hud!=0;
        }
        fclose(f);
    }
    if(override_fps&&mode_index(&next,override_fps)>=0)next.fps=override_fps;
    *m=next;
    return true;
}

void rgds_menu_init(RgdsMenu *m,const char *path,unsigned normal_fps,
                    unsigned smooth_fps,unsigned override_fps)
{
    unsigned modes[]={normal_fps,smooth_fps};
    /* Compatibility entry point: SM64's defaults stay unchanged. */
    if(!rgds_menu_init_modes(m,path,modes,normal_fps==smooth_fps?1:2,
                              smooth_fps,override_fps))
        memset(m,0,sizeof *m);
}

void rgds_menu_enable_video(RgdsMenu *m)
{
    m->video_options = true;
    FILE *f = m->settings_path ? fopen(m->settings_path, "r") : NULL;
    if (!f) return;
    char line[64], extra;
    unsigned smooth, integer;
    /* Keep the original FPS/HUD record readable by older ports. */
    if (fgets(line, sizeof line, f) && strchr(line, '\n') &&
        fgets(line, sizeof line, f) &&
        sscanf(line, "RGDSV1 %1u %1u %c", &smooth, &integer, &extra) == 2 &&
        smooth <= 1 && integer <= 1) {
        m->smooth_scale = smooth != 0;
        m->integer_scale = integer != 0;
    }
    unsigned light;
    if (fgets(line, sizeof line, f) && sscanf(line, "RGDSUI1 %1u %c", &light, &extra) == 1 && light <= 1)
        m->light_menu = light != 0;
    fclose(f);
}

void rgds_menu_enable_retro(RgdsMenu *m)
{
    if (!m->video_options) rgds_menu_enable_video(m);
    m->retro_options = true;
    m->retro_mode = RGDS_FX_OFF;
    m->retro_strength = 1;
    FILE *f = m->settings_path ? fopen(m->settings_path, "r") : NULL;
    if (!f) return;
    char line[64], extra;
    unsigned mode, strength;
    /* The extension follows the three existing records. Invalid data keeps
       the filter off; never changes FPS, HUD or other saved preferences. */
    bool complete = true;
    for (unsigned i=0; i<3; ++i)
        if (!fgets(line,sizeof line,f) || !strchr(line,'\n')) complete=false;
    if (complete && fgets(line,sizeof line,f) && strchr(line,'\n') &&
        sscanf(line,"RGDSCRT1 %1u %1u %c",&mode,&strength,&extra)==2 &&
        mode<RGDS_FX_COUNT && strength<RGDS_FX_STRENGTHS) {
        m->retro_mode=mode; m->retro_strength=strength;
    }
    fclose(f);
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
    bool ok = fprintf(f, "RGDSM1 %u %u\n", m->preferred_fps, (unsigned)m->hud) > 0;
    if (ok && m->video_options)
        ok = fprintf(f, "RGDSV1 %u %u\n", (unsigned)m->smooth_scale,
                     (unsigned)m->integer_scale) > 0;
    if (ok && m->video_options)
        ok = fprintf(f, "RGDSUI1 %u\n", (unsigned)m->light_menu) > 0;
    if (ok && m->retro_options)
        ok = fprintf(f, "RGDSCRT1 %u %u\n", m->retro_mode,m->retro_strength) > 0;
    ok = ok && fflush(f) == 0 && fsync(fd) == 0;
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
    if (m->external_navigation) {
        if ((down & RGDS_BACK) || ((down & RGDS_START) && !(held & RGDS_F))) close_menu(m);
        return 0;
    }
    if (down & RGDS_BACK) {
        if (m->page == RGDS_MAIN)
            close_menu(m);
        else {
            m->selected = m->page == RGDS_CONTROLS ? RGDS_HELP :
                (m->page == RGDS_VIDEO ? RGDS_QUIT : RGDS_QUIT + m->video_options);
            m->page = RGDS_MAIN;
        }
        return 0;
    }
    if (m->page == RGDS_CONTROLS)
        return 0;
    unsigned rows = m->page == RGDS_MAIN ? RGDS_ROWS + m->video_options :
        m->page == RGDS_VIDEO && m->retro_options ? 4 : 2;
    if (down & RGDS_UP)
        m->selected = (m->selected + rows - 1) % rows;
    if (down & RGDS_DOWN)
        m->selected = (m->selected + 1) % rows;
    if (m->page == RGDS_CONFIRM_EXIT) {
        if (down & (RGDS_LEFT|RGDS_RIGHT))
            m->selected ^= 1;
        if (down & (RGDS_OK|RGDS_START)) {
            if (m->selected)
                return RGDS_EXIT;
            m->page = RGDS_MAIN;
            m->selected = RGDS_QUIT + m->video_options;
        }
        return 0;
    }
    bool select = down & (RGDS_OK|RGDS_START);
    bool adjust = select || (down & (RGDS_LEFT|RGDS_RIGHT));
    if (m->page == RGDS_VIDEO) {
        if (!adjust) return 0;
        const bool left=(down&RGDS_LEFT)&&!select;
        if (m->selected == 0) m->smooth_scale = !m->smooth_scale;
        else if (m->selected == 1) m->integer_scale = !m->integer_scale;
        else if (m->selected == 2 && m->retro_options)
            m->retro_mode=(m->retro_mode+(left?RGDS_FX_COUNT-1:1))%RGDS_FX_COUNT;
        else if (m->selected == 3 && m->retro_options)
            m->retro_strength=(m->retro_strength+(left?RGDS_FX_STRENGTHS-1:1))%RGDS_FX_STRENGTHS;
        else return 0;
        return RGDS_CHANGED;
    }
    if (m->video_options && m->selected == RGDS_QUIT) {
        if (select) {
            m->page = RGDS_VIDEO;
            m->selected = 0;
        }
        return 0;
    }
    const unsigned item = m->selected == RGDS_QUIT + 1 ? RGDS_QUIT : m->selected;
    switch (item) {
    case RGDS_RESUME: if (select) close_menu(m); break;
    case RGDS_FPS:
        if(adjust&&m->fps_count>1){
            int i=mode_index(m,m->fps);
            unsigned delta=(down&RGDS_LEFT)&&!select?m->fps_count-1:1;
            unsigned next=((unsigned)(i<0?0:i)+delta)%m->fps_count;
            m->fps=m->preferred_fps=m->fps_modes[next];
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
