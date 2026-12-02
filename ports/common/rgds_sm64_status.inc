/* Included on the single SDL/GLES owner thread. Cached companion card,
 * redrawn only when game values change. Never reads the game framebuffer. */
#include "rgds_sm64_status.h"
static RgdsSm64Status banana_status;
static bool banana_status_enabled=true, banana_status_dirty=true;
static GLuint status_fbo,status_texture;
static bool status_failed;
static bool banana_fast_forward;

void rgds_sm64_publish_status(const RgdsSm64Status *s)
{
    if (!s) return;
    if (banana_status.valid!=s->valid || banana_status.course!=s->course ||
        banana_status.level!=s->level || banana_status.area!=s->area ||
        banana_status.act!=s->act || banana_status.lives!=s->lives ||
        banana_status.coins!=s->coins || banana_status.stars!=s->stars ||
        banana_status.power!=s->power || banana_status.course_stars!=s->course_stars) {
        banana_status=*s;
        banana_status_dirty=true;
    }
}
static void status_release(void)
{
    if(status_fbo)glDeleteFramebuffers(1,&status_fbo);
    if(status_texture)glDeleteTextures(1,&status_texture);
    status_fbo=status_texture=0;
}
static bool status_allocate(void)
{
    if(status_failed)return false;
    if(status_fbo)return true;
    GLint old;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&old);
    glGenTextures(1,&status_texture);
    glBindTexture(GL_TEXTURE_2D,status_texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,320,240,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D,(GLuint)old);
    glGenFramebuffers(1,&status_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,status_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,status_texture,0);
    const bool ok=glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    if(!ok){
        status_release();status_failed=true;
        fputs("[rgds-status] companion target unavailable\n",stderr);
    }
    return ok;
}
/* Upright layout written into bottom-up RGBA rows. One bounded upload per
 * changed status/measurement, rather than a GL clear for every glyph run. */
static uint8_t status_pixels[320u*240u*4u];
static void status_rect(void *ctx,int x,int y,int w,int h,unsigned rgb)
{
    (void)ctx;
    if(rgb==0x244c72)rgb=0x71323b;
    if(rgb==0x76d7ff)rgb=0xf29999;
    if(rgb==0x49617a)rgb=0x754149;
    if(rgb==0x131c27)rgb=0x29191d;
    if(rgb==0x1b2939)rgb=0x382328;
    for(int row=0;row<h;row++){
        uint8_t *out=status_pixels+((size_t)(239-y-row)*320+x)*4;
        for(int col=0;col<w;col++,out+=4){
            out[0]=(uint8_t)(rgb>>16);out[1]=(uint8_t)(rgb>>8);
            out[2]=(uint8_t)rgb;out[3]=255;
        }
    }
}
static void status_upload(void)
{
    GLint tex,pbo,alignment,row_length,skip_rows,skip_pixels;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&pbo);
    glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row_length);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,&skip_rows);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&skip_pixels);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    glBindTexture(GL_TEXTURE_2D,status_texture);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,320,240,GL_RGBA,GL_UNSIGNED_BYTE,status_pixels);
    glBindTexture(GL_TEXTURE_2D,(GLuint)tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,row_length);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,skip_rows);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,skip_pixels);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,(GLuint)pbo);
}
static void status_present(int width,int height)
{
    const bool full=banana_stack&&!menu_on_top;
    const bool companion=full&&banana_status_enabled&&banana_status.valid;
    const bool hud=banana_menu.hud;
    if(!companion&&!hud){banana_status_dirty=true;return;}
    if(width<=0||height<=0||!status_allocate())return;
    const RgdsPerfSnapshot *sample=rgds_perf_snapshot();
    const unsigned swap_target=banana_fast_forward?2u*banana_menu.normal_fps:banana_menu.fps;
    const unsigned tick_target=banana_fast_forward?2u*banana_menu.normal_fps:banana_menu.normal_fps;
    static uint64_t last_serial;
    static unsigned last_swap_target,last_tick_target;
    static bool last_full,last_companion,last_hud;
    const bool changed=last_full!=full||last_companion!=companion||last_hud!=hud||
        (hud&&(last_serial!=sample->serial||last_swap_target!=swap_target||last_tick_target!=tick_target));
    if(changed||(companion&&banana_status_dirty)){
        static const char *const courses[]={"","BOB-OMB BATTLEFIELD","WHOMP'S FORTRESS",
            "JOLLY ROGER BAY","COOL COOL MOUNTAIN","BIG BOO'S HAUNT","HAZY MAZE CAVE",
            "LETHAL LAVA LAND","SHIFTING SAND LAND","DIRE DIRE DOCKS","SNOWMAN'S LAND",
            "WET-DRY WORLD","TALL TALL MOUNTAIN","TINY-HUGE ISLAND","TICK TOCK CLOCK","RAINBOW RIDE"};
        const RgdsSm64Status *s=&banana_status;
        char place[64],progress[48],stats[48],health[48],rate[40];
        if(s->course>0&&s->course<16)
            snprintf(place,sizeof place,"%s",courses[s->course]);
        else snprintf(place,sizeof place,"LEVEL %d / AREA %d",s->level,s->area);
        if(s->course>0&&s->course<16){
            unsigned stars=0;
            for(unsigned i=0;i<7;i++)stars+=(s->course_stars>>i)&1u;
            snprintf(progress,sizeof progress,"ACT %d / STARS %u/7",s->act,stars);
        }else snprintf(progress,sizeof progress,"TOTAL STARS %d/120",s->stars);
        snprintf(stats,sizeof stats,"COINS %d   LIVES %d",s->coins,s->lives);
        snprintf(health,sizeof health,"POWER %d/8   TOTAL %d",s->power,s->stars);
        snprintf(rate,sizeof rate,"SPEED %s",banana_fast_forward?"2X TARGET":"1X");
        const char *rows[]={place,progress,stats,health,rate};
        char lines[RGDS_PERF_HUD_LINES][RGDS_PERF_HUD_COLS];
        const char *metrics[RGDS_PERF_HUD_LINES]={0};
        if(hud){
            rgds_perf_hud_text(lines,swap_target,tick_target);
            for(unsigned i=0;i<RGDS_PERF_HUD_LINES;i++)metrics[i]=lines[i];
        }
        rgds_menu_dashboard(status_rect,NULL,full,companion,rows,5,metrics,
            hud?RGDS_PERF_HUD_LINES:0,sample->history_ms,
            hud?sample->history_count:0,swap_target?1000.0f/(float)swap_target:0);
        status_upload();
        banana_status_dirty=false;
        last_full=full;last_companion=companion;last_hud=hud;last_serial=sample->serial;
        last_swap_target=swap_target;last_tick_target=tick_target;
    }
    const int panel_h=banana_stack?height/2:height;
    const GLboolean scissor=glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,status_fbo);
    if(full){
        const int w=(int64_t)width*240>(int64_t)panel_h*320?panel_h*4/3:width;
        const int h=w*3/4,x=(width-w)/2,y=(panel_h-h)/2;
        if(w>0&&h>0)glBlitFramebuffer(0,0,320,240,x,y,x+w,y+h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }else{
        /* A compact cached card, limited to the upper third of the game.
         * On a true single drawable the game remains visible underneath. */
        int w=width>=656?640:width>=336?320:width-16;
        const int limit=(panel_h/3)*320/120;
        if(w>limit)w=limit;
        const int h=w*120/320;
        if(w>0&&h>0&&h+16<=panel_h)
            glBlitFramebuffer(0,120,320,240,8,height-8-h,8+w,height-8,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    if(scissor)glEnable(GL_SCISSOR_TEST);
}
