#include "rgds_gles_panels.h"
#include <stdint.h>
#include <stddef.h>

static void panel_rect(void *ctx, int x, int y, int w, int h, unsigned rgb)
{
    const int top_y = *(const int *)ctx;
    glScissor(x, top_y - y - h, w, h);
    glClearColor(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f,
                 (rgb & 255) / 255.0f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

enum rgds_compose_result rgds_gles_compose_layers(GLuint source,
    int sw, int sh, int w, int h, bool stacked, bool ui_on_top,
    RgdsPanelDraw draw, void *user, const char *top_hint, bool smooth, bool integer,
    RgdsGamePlane effect, void *effect_ctx,const RgdsBlitLayer *layer,
    bool skip_covered_clear)
{
    if (sw <= 0 || sh <= 0 || w <= 0 || h <= 0)
        return RGDS_COMPOSE_SKIPPED;
    if (stacked && (w != 1024 || h != 1536))
        return RGDS_COMPOSE_BAD_STACK;
    const int panel_h = stacked ? h / 2 : h;
    const int mx = w / sw, my = panel_h / sh;
    const int multiple = integer ? (mx < my ? mx : my) : 0;
    const int viewport_w = multiple > 0 ? sw * multiple : (int64_t)w * sh > (int64_t)panel_h * sw ?
        (int)((int64_t)panel_h * sw / sh) : w;
    const int viewport_h = multiple > 0 ? sh * multiple : (int)((int64_t)viewport_w * sh / sw);
    if (viewport_w <= 0 || viewport_h <= 0)
        return RGDS_COMPOSE_SKIPPED;
    const int x = (w - viewport_w) / 2;
    const int y = h - panel_h + (panel_h - viewport_h) / 2;
    /* A full clear is normally inexpensive on tile GPUs. The no-clear
     * experiment is legal only when ordinary blits cover every pixel. */
    const bool full_game=viewport_w==w&&viewport_h==panel_h;
    const bool full_lower=layer&&layer->source&&layer->sw>0&&layer->sh>0&&
        layer->x==0&&layer->y==0&&layer->w==w&&layer->h==panel_h;
    const bool clear_needed=!(skip_covered_clear&&!draw&&!effect&&full_game&&
        (!stacked||full_lower));
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLint previous_box[4];
    GLfloat previous_clear[4];
    GLboolean previous_mask[4];
    if (draw)
        glGetIntegerv(GL_SCISSOR_BOX, previous_box);
    if(clear_needed||draw)glGetFloatv(GL_COLOR_CLEAR_VALUE, previous_clear);
    glGetBooleanv(GL_COLOR_WRITEMASK, previous_mask);
    const bool mask_changed=!previous_mask[0]||!previous_mask[1]||!previous_mask[2]||!previous_mask[3];
    if(scissor)glDisable(GL_SCISSOR_TEST);
    if(mask_changed)glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if(clear_needed){
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
    if (!effect || !effect(effect_ctx,x,y,viewport_w,viewport_h))
        glBlitFramebuffer(0, 0, sw, sh, x, y,
            x + viewport_w, y + viewport_h, GL_COLOR_BUFFER_BIT, smooth ? GL_LINEAR : GL_NEAREST);
    if(layer&&layer->source&&layer->sw>0&&layer->sh>0&&layer->w>0&&layer->h>0){
        glBindFramebuffer(GL_READ_FRAMEBUFFER,layer->source);
        glBlitFramebuffer(layer->sx,layer->sy,layer->sx+layer->sw,layer->sy+layer->sh,
            layer->x,layer->y,layer->x+layer->w,layer->y+layer->h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (draw) {
        glEnable(GL_SCISSOR_TEST);
        int top_y = ui_on_top ? h : panel_h;
        if (stacked && !ui_on_top && top_hint)
            rgds_menu_hud(panel_rect, &h, w, panel_h, top_hint);
        draw(panel_rect, &top_y, w, panel_h, user);
        glScissor(previous_box[0], previous_box[1], previous_box[2], previous_box[3]);
    }
    if(mask_changed)glColorMask(previous_mask[0], previous_mask[1], previous_mask[2], previous_mask[3]);
    if(clear_needed||draw)glClearColor(previous_clear[0], previous_clear[1], previous_clear[2], previous_clear[3]);
    if (scissor)
        glEnable(GL_SCISSOR_TEST);
    else if(draw)
        glDisable(GL_SCISSOR_TEST);
    return RGDS_COMPOSE_OK;
}


enum rgds_compose_result rgds_gles_compose_effect(GLuint source,
    int sw,int sh,int w,int h,bool stacked,bool ui_on_top,
    RgdsPanelDraw draw,void *user,const char *top_hint,bool smooth,bool integer,
    RgdsGamePlane effect,void *effect_ctx)
{
    return rgds_gles_compose_layers(source,sw,sh,w,h,stacked,ui_on_top,draw,user,
        top_hint,smooth,integer,effect,effect_ctx,NULL,false);
}

enum rgds_compose_result rgds_gles_compose_scaled(GLuint source,
    int sw, int sh, int w, int h, bool stacked, bool ui_on_top,
    RgdsPanelDraw draw, void *user, const char *top_hint, bool smooth, bool integer)
{
    return rgds_gles_compose_effect(source,sw,sh,w,h,stacked,ui_on_top,
        draw,user,top_hint,smooth,integer,NULL,NULL);
}

enum rgds_compose_result rgds_gles_compose_panels(GLuint source,
    int sw, int sh, int w, int h, bool stacked, bool ui_on_top,
    RgdsPanelDraw draw, void *user, const char *top_hint)
{
    return rgds_gles_compose_scaled(source, sw, sh, w, h, stacked, ui_on_top,
                                    draw, user, top_hint, false, false);
}
