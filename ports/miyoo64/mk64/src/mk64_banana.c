#include "mk64_banana.h"
#include "mk64_race_panel.h"
#include "rgds_pixel_panel.h"
#include "rgds_gles_panels.h"
#include "rgds_sdl_menu_input.h"
#include "rgds_oot_skin.h"
#include "rgds_menu.h"
#include "rgds_present_clock.h"
#include "mk64_fault.h"
#include <time.h>
#include "savestate.h"
#include <ultra64.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void port_request_exit(void);
extern void controller_sdl_key(int, bool);
extern const char *port_save_path(const char *);
extern void port_audio_out_gap(int);
extern void port_audio_backstop_enable(int);

static SDL_Window *window SAVESTATE_EXCLUDE;
static SDL_GLContext gl SAVESTATE_EXCLUDE;
static SDL_Renderer *fallback SAVESTATE_EXCLUDE;
static SDL_Texture *fallback_top SAVESTATE_EXCLUDE, *fallback_lower SAVESTATE_EXCLUDE;
static RgdsSdlMenuInput input SAVESTATE_EXCLUDE;
static RgdsPixelPanel top SAVESTATE_EXCLUDE, lower SAVESTATE_EXCLUDE;
static RgdsMenu hotkey SAVESTATE_EXCLUDE;
static RgdsPresentClock tick_clock SAVESTATE_EXCLUDE;
static bool nopace SAVESTATE_EXCLUDE;
static RgdsOotMenu menu SAVESTATE_EXCLUDE;
static Mk64RaceHud racing SAVESTATE_EXCLUDE;
static bool snapshot_pending SAVESTATE_EXCLUDE, snapshot_valid SAVESTATE_EXCLUDE;
static const char *hud_dump_path SAVESTATE_EXCLUDE;
static bool profile_video SAVESTATE_EXCLUDE, native_submitted SAVESTATE_EXCLUDE;
static bool touch_pending SAVESTATE_EXCLUDE;
static int touch_x SAVESTATE_EXCLUDE,touch_y SAVESTATE_EXCLUDE;
static struct { uint64_t hud, upload, compose, swap, hz; unsigned count; } samples SAVESTATE_EXCLUDE;
static uint32_t hud[MK64_HUD_W * MK64_HUD_H] SAVESTATE_EXCLUDE;
static uint32_t page[RGDS_OOT_W*RGDS_OOT_H] SAVESTATE_EXCLUDE;
static uint32_t frozen[320*240] SAVESTATE_EXCLUDE;
static bool stacked SAVESTATE_EXCLUDE, dual_confirmed SAVESTATE_EXCLUDE, open SAVESTATE_EXCLUDE;
/* A valid drawable is not proof that the companion HUD was submitted. */
static bool companion_submitted SAVESTATE_EXCLUDE;
static int layout_hud SAVESTATE_EXCLUDE = 1, smooth SAVESTATE_EXCLUDE;
static int hud_style SAVESTATE_EXCLUDE = MK64_LAYOUT_LEGACY;
static const char *const hud_styles[]={"Dashboard","Clean","MK7","MKDS","MKDS 2","Classic"};
static char settings[512] SAVESTATE_EXCLUDE;
static int freeze_w SAVESTATE_EXCLUDE, freeze_h SAVESTATE_EXCLUDE;
static uint16_t pad_held SAVESTATE_EXCLUDE, held SAVESTATE_EXCLUDE, repeat_key SAVESTATE_EXCLUDE;
static Uint32 repeat_at SAVESTATE_EXCLUDE;

enum { RESUME=3, EXIT_GAME };
static const RgdsOotRow general[]={
    {"Resume","Return to the race or game menu.",RGDS_OOT_ACTION,NULL,NULL,0,RESUME},
    {"Exit game","Press A twice to return to BananaOS Ports.",RGDS_OOT_ACTION,NULL,NULL,0,EXIT_GAME},
};
static const RgdsOotRow video[]={
    {"Race dashboard","Show the map, standings, lap and time on the lower panel.",RGDS_OOT_SWITCH,&layout_hud,NULL,1,0},
    {"Smooth scaling","Filter only the final display; the game stays at 320 x 240.",RGDS_OOT_SWITCH,&smooth,NULL,1,0},
    {"HUD layout","Original-art previews. Classic retains the stock upper HUD.",RGDS_OOT_CHOICE,&hud_style,hud_styles,MK64_LAYOUT_CLASSIC,0},
    {"Frame rate","Original timing. No interpolation or fast forward in this build.",RGDS_OOT_INFO,NULL,NULL,0,0},
};
static const RgdsOotRow controls[]={
    {"Left stick / D-pad","Steer the kart or navigate game menus.",RGDS_OOT_INFO,NULL,NULL,0,0},
    {"A / B","Accelerate / brake and reverse.",RGDS_OOT_INFO,NULL,NULL,0,0},
    {"L / R","Use item / hop and drift.",RGDS_OOT_INFO,NULL,NULL,0,0},
    {"START / F + START","Pause in-game / open this overlay.",RGDS_OOT_INFO,NULL,NULL,0,0},
};
#define TAB(name, rows) {name,rows,sizeof(rows)/sizeof(rows[0]),RGDS_OOT_NO_SLOTS,NULL}
static const RgdsOotTab tabs[]={
    TAB("General",general), TAB("Graphics",video), TAB("Controls",controls),
};

void mk64_banana_init(const char *name, int w, int h)
{
    const char *request=getenv("MK64_RGDS_STACK");
    stacked=request && !strcmp(request,"1");
    hud_dump_path=getenv("MK64_RGDS_HUD_DUMP");
    const char *profile=getenv("MK64_RGDS_PROFILE");
    profile_video=profile && !strcmp(profile,"1");
    const char *art=getenv("MK64_RGDS_NATIVE_HUD");
    hud_style=art && !strcmp(art,"1") ? MK64_LAYOUT_MK7 : MK64_LAYOUT_LEGACY;
    samples.hz=profile_video ? SDL_GetPerformanceFrequency() : 0;
    const char *skip=getenv("MK64_NOPACE");
    nopace=skip && !strcmp(skip,"1");
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    rgds_sdl_menu_input_init(&input,getenv("RGDS_MENU_F_BUTTON"));
    rgds_menu_init(&hotkey,NULL,30,30,0);
    hotkey.external_navigation=true;
    snprintf(settings,sizeof settings,"%s",port_save_path("rgds-display.cfg"));
    FILE *f=fopen(settings,"r");
    if(f) {
        int map, filter, style;
        const int fields=fscanf(f,"%d %d %d",&map,&filter,&style);
        if(fields>=2 && (map==0 || map==1) && (filter==0 || filter==1)) {
            layout_hud=map; smooth=filter;
            if(fields==3 && style>=MK64_LAYOUT_LEGACY && style<=MK64_LAYOUT_CLASSIC) hud_style=style;
        }
        fclose(f);
    }
    menu=(RgdsOotMenu){.tabs=tabs,.tab_count=sizeof(tabs)/sizeof(tabs[0]),.red=true};
    const char *driver=SDL_GetCurrentVideoDriver();
    if (driver && !strcmp(driver,"dummy")) return; /* deterministic QEMU lane */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    window=SDL_CreateWindow(name,SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
        stacked ? 1024 : w*2,stacked ? 1536 : h*2,SDL_WINDOW_OPENGL|SDL_WINDOW_SHOWN);
    if (window) gl=SDL_GL_CreateContext(window);
    if (gl) {
        SDL_GL_SetSwapInterval(0); /* donor owns game cadence */
        printf("video: GLES presenter, stack requested=%d\n",stacked);
        return;
    }
    fprintf(stderr,"video: GLES unavailable: %s; trying SDL2 software\n",SDL_GetError());
    if (window) SDL_DestroyWindow(window);
    window=SDL_CreateWindow(name,SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
        stacked ? 1024 : w*2,stacked ? 1536 : h*2,SDL_WINDOW_SHOWN);
    if (window) fallback=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if (!fallback) { fprintf(stderr,"video: no display path: %s\n",SDL_GetError()); port_request_exit(); }
}
void mk64_banana_shutdown(void)
{
    if (gl) {
        rgds_pixel_panel_destroy(&top);
        rgds_pixel_panel_destroy(&lower);
        SDL_GL_DeleteContext(gl);
    }
    SDL_DestroyTexture(fallback_top);
    SDL_DestroyTexture(fallback_lower);
    SDL_DestroyRenderer(fallback);
    SDL_DestroyWindow(window);
    rgds_sdl_menu_input_close(&input);
}
static void copy_dimmed(void)
{
    for (int y=0;y<RGDS_OOT_H;++y) for (int x=0;x<RGDS_OOT_W;++x) {
        const uint32_t c=freeze_w ? frozen[(y*freeze_h/RGDS_OOT_H)*freeze_w+x*freeze_w/RGDS_OOT_W] : 0;
        page[y*RGDS_OOT_W+x]=(c & 0x00fcfcfc)>>2;
    }
}
static bool draw(const Uint32 *pixels,int w,int h,const Uint32 *other,int ow,int oh)
{
    int dw=0,dh=0;
    if (!pixels || w <= 0 || h <= 0) return false;
    if (other && (ow <= 0 || oh <= 0)) other=NULL;
    if (gl) {
        SDL_GL_GetDrawableSize(window,&dw,&dh);
        const bool dual=stacked && dw==1024 && dh==1536;
        if (stacked && !dual && dw>0 && dh>0) {
            static bool warned;
            if (!warned) { warned=true; fprintf(stderr,"video: unexpected drawable %dx%d; one-panel fallback\n",dw,dh); }
        }
        static bool announced;
        if (!announced) {
            announced=true;
            printf("video: drawable %dx%d, %s presentation\n",dw,dh,dual?"dual-panel":"single-panel");
        }
        dual_confirmed=dual;
        const bool measure=profile_video && samples.hz && !open;
        const uint64_t t0=measure ? SDL_GetPerformanceCounter() : 0;
        mk64_diag_phase=MK64_PIXEL_UPLOAD;
        if (dw <= 0 || dh <= 0) return false;
        if (!rgds_pixel_panel_upload(&top,pixels,w,h)) {
            static bool logged;
            if (!logged) { logged=true; fprintf(stderr,"video: top texture upload failed\n"); }
            return false;
        }
        bool lower_ready=dual && other && rgds_pixel_panel_upload(&lower,other,ow,oh);
        if (dual && other && !lower_ready) {
            static bool logged;
            if (!logged) { logged=true; fprintf(stderr,"video: companion upload failed; restoring native map on next game tick\n"); }
        }
        const uint64_t t1=measure ? SDL_GetPerformanceCounter() : 0;
        mk64_diag_phase=MK64_PANEL_COMPOSE;
        if (rgds_gles_compose_scaled(top.fbo,w,h,dw,dh,dual,false,NULL,NULL,NULL,smooth,false)!=RGDS_COMPOSE_OK) return false;
        glDisable(GL_SCISSOR_TEST);
        if (lower_ready) {
            rgds_pixel_panel_draw(&lower,dw,dh/2,0);
            if (glGetError()!=GL_NO_ERROR) lower_ready=false;
        }
        const uint64_t t2=measure ? SDL_GetPerformanceCounter() : 0;
        mk64_diag_phase=MK64_PANEL_SWAP;
        SDL_GL_SwapWindow(window);
        if (measure) {
            samples.upload+=t1-t0;
            samples.compose+=t2-t1;
            samples.swap+=SDL_GetPerformanceCounter()-t2;
            if (++samples.count==300) {
                const double scale=1000.0/(samples.hz * (double)samples.count);
                printf("VIDEO 300 presents: HUD %.3f ms, upload %.3f ms, compose %.3f ms, swap call %.3f ms\n",
                    samples.hud*scale,samples.upload*scale,samples.compose*scale,samples.swap*scale);
                samples.hud=samples.upload=samples.compose=samples.swap=samples.count=0;
            }
        }
        return lower_ready;
    } else if (fallback) {
        if (SDL_GetRendererOutputSize(fallback,&dw,&dh)!=0 || dw <= 0 || dh <= 0) {
            dual_confirmed=false;
            return false;
        }
        const bool dual=stacked && dw==1024 && dh==1536;
        dual_confirmed=dual;
        bool lower_ready=false;
        const int ph=dual ? dh/2 : dh;
        SDL_SetRenderDrawColor(fallback,0,0,0,255);
        SDL_RenderClear(fallback);
        if (pixels) {
            int tw=0,th=0;
            if (fallback_top) SDL_QueryTexture(fallback_top,NULL,NULL,&tw,&th);
            if (!fallback_top || tw!=w || th!=h) {
                SDL_DestroyTexture(fallback_top);
                fallback_top=SDL_CreateTexture(fallback,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,w,h);
            }
            SDL_Rect r={(dw-ph*4/3)/2,0,ph*4/3,ph};
            if (r.w>dw) r=(SDL_Rect){0,(ph-dw*3/4)/2,dw,dw*3/4};
            if (fallback_top && !SDL_UpdateTexture(fallback_top,NULL,pixels,w*4))
                SDL_RenderCopy(fallback,fallback_top,NULL,&r);
        }
        if (dual && other) {
            int tw=0,th=0;
            if (fallback_lower) SDL_QueryTexture(fallback_lower,NULL,NULL,&tw,&th);
            if (!fallback_lower || tw!=ow || th!=oh) {
                SDL_DestroyTexture(fallback_lower);
                fallback_lower=SDL_CreateTexture(fallback,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,ow,oh);
            }
            SDL_Rect r={0,ph,dw,ph};
            if (fallback_lower && !SDL_UpdateTexture(fallback_lower,NULL,other,ow*4))
                lower_ready=SDL_RenderCopy(fallback,fallback_lower,NULL,&r)==0;
        }
        SDL_RenderPresent(fallback);
        return lower_ready;
    }
    dual_confirmed=false;
    return false;
}
static void asset_rect(void *unused,int x,int y,int w,int h,unsigned rgb)
{
    (void)unused;
    for (int j=y;j<y+h;++j) for (int i=x;i<x+w;++i)
        page[j*RGDS_OOT_W+i]=0xff000000u|rgb;
}
void mk64_banana_asset_error(const char *detail)
{
    fprintf(stderr,"assets: startup blocked: %s; replace mk64 and data/assets.bin from the same ZIP. Saves were not changed.\n",detail);
    if (getenv("MK64_ASSETS_ONLY")) return;  /* CI is noninteractive. */
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER)!=0) return;
    if (!strcmp(SDL_GetCurrentVideoDriver(),"dummy")) { SDL_Quit(); return; }
    mk64_banana_init("MK64 - Cache error",320,240);
    if (gl || fallback) {
        for (size_t i=0;i<sizeof page/sizeof page[0];++i) page[i]=0xff151922;
        const char *rows[]={"Cache missing, damaged or for another build",
            "Replace MK64 and ASSETS.BIN together",
            "Keep your saves and settings"};
        rgds_menu_draw(asset_rect,NULL,RGDS_OOT_W,RGDS_OOT_H,"MARIO KART 64",rows,3,-1,"PRESS A OR START TO RETURN");
        draw(page,RGDS_OOT_W,RGDS_OOT_H,NULL,0,0);
        const Uint32 deadline=SDL_GetTicks()+12000;
        while (!SDL_TICKS_PASSED(SDL_GetTicks(),deadline)) {
            SDL_Event e;
            if (SDL_WaitEventTimeout(&e,100) && (e.type==SDL_QUIT || e.type==SDL_KEYDOWN || e.type==SDL_CONTROLLERBUTTONDOWN)) break;
            bool disconnected;
            if (rgds_sdl_menu_poll(&input,&disconnected)&(RGDS_OK|RGDS_START)) break;
        }
    }
    mk64_banana_shutdown();
    SDL_Quit();
}
static bool ready_snapshot(void)
{
    if (!dual_confirmed || !layout_hud) return false;
    if (!snapshot_pending) {
        snapshot_valid=mk64_hud_read_donor(&racing,hud_style!=MK64_LAYOUT_LEGACY);
        snapshot_pending=true;
    }
    return snapshot_valid;
}

int mk64_banana_replaces_map(void)
{
    if (hud_style==MK64_LAYOUT_CLASSIC || !ready_snapshot()) return 0;
    if (hud_style!=MK64_LAYOUT_LEGACY && !racing.allow_moves) return 0;
    return companion_submitted && racing.map_width && racing.map_height;
}

int mk64_banana_hud_replaces(unsigned mask)
{
    if (!ready_snapshot() || !native_submitted || !companion_submitted) return 0;
    return (mk64_hud_layout_moves(&racing,(enum Mk64HudLayout)hud_style)&mask)!=0;
}

static void dump_hud_diagnostic(void)
{
    static bool written SAVESTATE_EXCLUDE;
    const char *path=hud_dump_path;
    if (!path || written || !racing.time_valid || racing.time_cs<200 || !racing.racer_count) return;
    FILE *f=fopen(path,"wb");
    if (!f) return;
    fprintf(f,"P6\n%d %d\n255\n",MK64_HUD_W,MK64_HUD_H);
    for (size_t i=0; i<sizeof hud/sizeof hud[0]; ++i) {
        const unsigned char rgb[3]={hud[i]>>16,hud[i]>>8,hud[i]};
        if (fwrite(rgb,1,3,f)!=3) { fclose(f); return; }
    }
    if (fclose(f)==0) {
        written=true;
        printf("companion: %u racers, lap %u, live %u cs, map %ux%u\n",
            racing.racer_count,racing.lap,racing.time_cs,racing.map_width,racing.map_height);
    }
}
void mk64_banana_present(const Uint32 *pixels,int w,int h)
{
    if(pixels && w==320 && h==240) { memcpy(frozen,pixels,sizeof frozen); freeze_w=w; freeze_h=h; }
    const bool measure=profile_video && samples.hz && gl && !open;
    const uint64_t t0=measure ? SDL_GetPerformanceCounter() : 0;
    const bool valid=stacked && layout_hud &&
        (snapshot_pending ? snapshot_valid : mk64_hud_read_donor(&racing,hud_style!=MK64_LAYOUT_LEGACY));
    const bool native=valid && hud_style!=MK64_LAYOUT_LEGACY &&
        mk64_hud_draw_layout(&racing,(enum Mk64HudLayout)hud_style,hud,MK64_HUD_W,sizeof hud/sizeof hud[0]);
    const bool show=native || (valid && mk64_hud_draw(&racing,hud,MK64_HUD_W,sizeof hud/sizeof hud[0]));
    snapshot_pending=false;
    if (measure) samples.hud+=SDL_GetPerformanceCounter()-t0;
    if (show) dump_hud_diagnostic();
    companion_submitted=draw(pixels,w,h,show ? hud : NULL,MK64_HUD_W,MK64_HUD_H);
    native_submitted=companion_submitted && native;
}

void mk64_banana_event(const SDL_Event *event)
{
    if (event->type==SDL_QUIT) port_request_exit();
    if (event->type==SDL_FINGERDOWN && open && dual_confirmed && !touch_pending) {
        const float x=event->tfinger.x,y=event->tfinger.y;
        /* Banana's patched SDL normalizes touch over the stacked window. */
        if (x>=0 && x<1 && y>=.5f && y<1) {
            touch_x=(int)(x*RGDS_OOT_W);
            touch_y=(int)((y-.5f)*2*RGDS_OOT_H);
            touch_pending=true;
        }
    }
    if (event->type==SDL_WINDOWEVENT && event->window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
        rgds_sdl_menu_reset_keys(&input);
        for(int k=0;k<512;k++) controller_sdl_key(k,false);
    }
    if (event->type==SDL_KEYDOWN || event->type==SDL_KEYUP) {
        const bool down=event->type==SDL_KEYDOWN;
        rgds_sdl_menu_keys(&input,event->key.keysym.scancode,down);
        controller_sdl_key(event->key.keysym.scancode,down && !open);
    }
}

static void audio_pause(bool pause)
{
    if(pause) { port_audio_backstop_enable(0); port_audio_out_gap(1); }
    else { port_audio_out_gap(0); port_audio_backstop_enable(1); }
}
static void reset_keys(void)
{
    for (int k=0;k<512;++k) controller_sdl_key(k,false);
}
static void close_menu(void)
{
    hotkey.page=RGDS_CLOSED;
    open=false;
    touch_pending=false;
    hotkey.release[0]|=hotkey.held[0];
    hotkey.release[1]|=hotkey.held[1];
    audio_pause(false);
    reset_keys();
}
bool mk64_banana_pump_menu(void)
{
    snapshot_pending=false; /* never reuse state across game ticks */
    SDL_Event e;
    while (SDL_PollEvent(&e)) mk64_banana_event(&e);
    bool disconnected;
    pad_held=rgds_sdl_menu_poll(&input,&disconnected);
    (void)disconnected;
    const uint16_t now_held=input.keyboard|pad_held;
    uint16_t edges=now_held & ~held;
    held=now_held;
    const Uint32 now=SDL_GetTicks();
    if (!open) {
        rgds_menu_input(&hotkey,0,input.keyboard);
        rgds_menu_input(&hotkey,1,pad_held);
        if(hotkey.page==RGDS_CLOSED) return false;
        open=true;
        companion_submitted=native_submitted=false;
        touch_pending=false;
        tick_clock=(RgdsPresentClock){0};
        repeat_key=0;
        reset_keys();
        audio_pause(true);
        rgds_oot_skin_open(&menu,now);
        edges=0;
    } else {
        hotkey.held[0]=input.keyboard;
        hotkey.held[1]=pad_held;
    }
    const uint16_t nav=held & (RGDS_UP|RGDS_DOWN|RGDS_LEFT|RGDS_RIGHT);
    if (nav!=repeat_key) { repeat_key=nav; repeat_at=now+350; }
    else if(nav && SDL_TICKS_PASSED(now,repeat_at)) { edges|=nav; repeat_at=now+70; }
    if (edges || touch_pending) {
        int result=0;
#define KEY(flags, key) if (edges & (flags)) result=rgds_oot_skin_key(&menu,key,now)
        KEY(RGDS_BACK|RGDS_MENU|RGDS_START, RGDS_OOT_CLOSE);
        else KEY(RGDS_TAB_PREV, RGDS_OOT_PREV);
        else KEY(RGDS_TAB_NEXT, RGDS_OOT_NEXT);
        else KEY(RGDS_UP, RGDS_OOT_UP);
        else KEY(RGDS_DOWN, RGDS_OOT_DOWN);
        else KEY(RGDS_LEFT, RGDS_OOT_LEFT);
        else KEY(RGDS_RIGHT, RGDS_OOT_RIGHT);
        else KEY(RGDS_OK, RGDS_OOT_OK);
        else if(touch_pending) result=rgds_oot_skin_touch(&menu,touch_x,touch_y,now);
#undef KEY
        touch_pending=false;
        if (result==RGDS_OOT_CHANGED) {
            char tmp[sizeof settings+16];
            if (snprintf(tmp,sizeof tmp,"%s.tmp",settings)<(int)sizeof tmp) {
                FILE *f=fopen(tmp,"w");
                if(f) {
                    bool ok=fprintf(f,"%d %d %d\n",layout_hud,smooth,hud_style)>0;
                    if(fclose(f)!=0 || !ok || rename(tmp,settings)!=0) {
                        fprintf(stderr,"settings: failed to replace %s; keeping previous settings\n",settings);
                        remove(tmp);
                    }
                }
            }
        }
        if (result==RGDS_OOT_CLOSED || result==RESUME) close_menu();
        else if(result==EXIT_GAME) {
            /* The shared skin already required two A presses on this row. */
            close_menu();
            port_request_exit();
            return true;
        }
    }
    if (!open) return false;
    if(rgds_oot_skin_dirty(&menu,now)) {
        copy_dimmed();
        rgds_oot_skin_draw(&menu,page,now);
        if (!dual_confirmed || !draw(frozen,320,240,page,RGDS_OOT_W,RGDS_OOT_H))
            draw(page,RGDS_OOT_W,RGDS_OOT_H,NULL,0,0);
    }
    SDL_Delay(8);
    return true;
}
void mk64_banana_pace(void)
{
    if (nopace) return;
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC,&now)) return;
    const uint64_t ns=(uint64_t)now.tv_sec*1000000000+now.tv_nsec;
    const uint64_t wait=rgds_present_wait(&tick_clock,ns,1000000000,30);
    if (!wait) return;
    const uint64_t next=ns+wait;
    const struct timespec target={.tv_sec=next/1000000000,.tv_nsec=next%1000000000};
    while (clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&target,NULL)==EINTR) {}
}
void mk64_banana_control(Uint16 *buttons,Sint8 *x,Sint8 *y)
{
    if(open || rgds_menu_blocked(&hotkey,0) || rgds_menu_blocked(&hotkey,1)) {
        *buttons=0; *x=0; *y=0; return;
    }
    SDL_GameController *p=input.pad;
    if(!p) return;
    int ax=SDL_GameControllerGetAxis(p,SDL_CONTROLLER_AXIS_LEFTX);
    int ay=SDL_GameControllerGetAxis(p,SDL_CONTROLLER_AXIS_LEFTY);
    if(abs(ax)>5000) *x=ax*80/32768;
    if(abs(ay)>5000) *y=-ay*80/32768;
    if(pad_held & RGDS_LEFT) *x=-80;
    if(pad_held & RGDS_RIGHT) *x=80;
    if(pad_held & RGDS_UP) *y=80;
    if(pad_held & RGDS_DOWN) *y=-80;
    if(pad_held & RGDS_OK) *buttons|=CONT_A;
    if(pad_held & RGDS_BACK) *buttons|=CONT_B;
    if(pad_held & RGDS_START) *buttons|=CONT_START;
    if(pad_held & RGDS_TAB_PREV) *buttons|=CONT_G;
    if(pad_held & RGDS_TAB_NEXT) *buttons|=CONT_R;
    if(SDL_GameControllerGetButton(p,SDL_CONTROLLER_BUTTON_BACK)) *buttons|=CONT_F;
}
