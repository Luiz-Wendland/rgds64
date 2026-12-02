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
static void status_rect(void *ctx,int x,int y,int w,int h,unsigned rgb)
{
    (void)ctx;
    /* Keep the compact font renderer but use Mario's red accent. */
    if(rgb==0x244c72)rgb=0x71323b;
    if(rgb==0x76d7ff)rgb=0xf29999;
    if(rgb==0x49617a)rgb=0x754149;
    if(rgb==0x131c27)rgb=0x29191d;
    if(rgb==0x1b2939)rgb=0x382328;
    glScissor(x,240-y-h,w,h);
    glClearColor(((rgb>>16)&255)/255.0f,((rgb>>8)&255)/255.0f,(rgb&255)/255.0f,1);
    glClear(GL_COLOR_BUFFER_BIT);
}
static void status_present(int width,int height)
{
    static char previous_hud[64];
    static bool previous_show;
    if(previous_show!=banana_menu.hud||strcmp(previous_hud,hud_label)!=0){
        previous_show=banana_menu.hud;
        memcpy(previous_hud,hud_label,sizeof previous_hud);
        banana_status_dirty=true;
    }
    if(!banana_stack||menu_on_top||!banana_status_enabled||!banana_status.valid||!status_allocate())return;
    const int panel_h=height/2;
    GLint box[4]; GLfloat clear[4]; GLboolean mask[4];
    const GLboolean scissor=glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_SCISSOR_BOX,box);glGetFloatv(GL_COLOR_CLEAR_VALUE,clear);
    glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDisable(GL_SCISSOR_TEST);
    if(banana_status_dirty){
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
            snprintf(progress,sizeof progress,"ACT %d  /  STARS %u/7",s->act,stars);
        }else snprintf(progress,sizeof progress,"TOTAL STARS %d/120",s->stars);
        snprintf(stats,sizeof stats,"COINS %d  LIVES %d",s->coins,s->lives);
        snprintf(health,sizeof health,"POWER %d/8  TOTAL %d",s->power,s->stars);
        snprintf(rate,sizeof rate,"SPEED %s",banana_fast_forward?"2X TARGET":"1X");
        const char *rows[]={place,progress,stats,health,rate,hud_label};
        glBindFramebuffer(GL_FRAMEBUFFER,status_fbo);
        glClearColor(0.06f,0.035f,0.04f,1);glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        rgds_menu_draw(status_rect,NULL,320,240,"SUPER MARIO 64",rows,banana_menu.hud?6:5,-1,"F+START   PORT MENU");
        glDisable(GL_SCISSOR_TEST);
        banana_status_dirty=false;
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,status_fbo);
    const int w=(int64_t)width*240>(int64_t)panel_h*320?panel_h*4/3:width;
    const int h=w*3/4,x=(width-w)/2,y=(panel_h-h)/2;
    glBlitFramebuffer(0,0,320,240,x,y,x+w,y+h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glScissor(box[0],box[1],box[2],box[3]);
    glClearColor(clear[0],clear[1],clear[2],clear[3]);
    glColorMask(mask[0],mask[1],mask[2],mask[3]);
    if(scissor)glEnable(GL_SCISSOR_TEST);
}
