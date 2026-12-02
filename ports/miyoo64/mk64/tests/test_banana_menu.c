/* The actual BananaOS menu/input/compositor, with a synthetic game frame. */
#include "mk64_banana.h"
#include "mk64_race_panel.h"
#include "mk64_fault.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int stopped, pause_calls, resume_calls, snapshots;
extern int mk64_banana_replaces_map(void);
static bool key_state[512];
void port_request_exit(void) { ++stopped; }
void controller_sdl_key(int k,bool down) { if(k>=0 && k<512) key_state[k]=down; }
const char *port_save_path(const char *unused) { (void)unused; return getenv("MK64_TEST_SETTINGS"); }
void port_audio_out_gap(int begin) { if(begin) ++pause_calls; else ++resume_calls; }
void port_audio_backstop_enable(int unused) { (void)unused; }
int savestate_slot_exists(int unused) { (void)unused; return 0; }
int savestate_slot_valid(int unused) { (void)unused; return 0; }
void savestate_request_save(int unused) { (void)unused; abort(); }
void savestate_request_load(int unused) { (void)unused; abort(); }
static bool active_race;
bool mk64_hud_read_donor(Mk64RaceHud *r,bool with_art) {
    (void)with_art;
    static const uint8_t map[2]={0xff,0xff};
    ++snapshots;
    const Mk64HudInput state={.active=active_race,.mode=MK64_HUD_GP,
        .outline_i4=map,.outline_size=sizeof map,.width=2,.height=2,
        .marker_scale=1,.lap=1,.max_laps=3};
    return mk64_hud_capture(r,&state);
}
static void key(SDL_Scancode code,bool down) {
    SDL_Event ev={.type=down?SDL_KEYDOWN:SDL_KEYUP};
    ev.key.keysym.scancode=code;
    assert(SDL_PushEvent(&ev)==1);
}
int main(void) {
    static uint32_t sample[320*240];
    for(unsigned i=0;i<320*240;++i) sample[i]=0xff3d607c;
    assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER)==0);
    mk64_banana_init("MK64 test",320,240);
    mk64_banana_present(sample,320,240);
    assert(!stopped && mk64_diag_phase==MK64_PANEL_SWAP);
    snapshots=0;
    assert(mk64_banana_replaces_map()==0);
    assert(mk64_banana_replaces_map()==0);
    mk64_banana_present(sample,320,240);
    assert(snapshots==(getenv("MK64_RGDS_STACK")[0]=='1' && !getenv("MK64_SETTINGS_READ") ? 1 : 0));
    if (getenv("MK64_RGDS_PROFILE")) {
        for (unsigned i=0;i<298;++i) mk64_banana_present(sample,320,240);
    }
    if (getenv("MK64_RGDS_STACK")[0]=='1' && !getenv("MK64_SETTINGS_READ")) {
        active_race=true;
        assert(!mk64_banana_pump_menu());
        assert(!mk64_banana_replaces_map()); /* no lower submission yet */
        mk64_banana_present(sample,320,240);
        assert(!mk64_banana_pump_menu());
        assert(mk64_banana_replaces_map());
        mk64_banana_present(NULL,320,240); /* failed presentation must restore map */
        assert(!mk64_banana_pump_menu());
        assert(!mk64_banana_replaces_map());
        mk64_banana_present(sample,320,240);
        assert(!mk64_banana_pump_menu());
        assert(mk64_banana_replaces_map());
    }
    key(SDL_SCANCODE_F,true); key(SDL_SCANCODE_RETURN,true);
    assert(mk64_banana_pump_menu() && pause_calls==1 && !key_state[SDL_SCANCODE_RETURN]);
    key(SDL_SCANCODE_F,false);key(SDL_SCANCODE_RETURN,false);
    assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_PAGEDOWN,true); assert(mk64_banana_pump_menu()); /* graphics */
    key(SDL_SCANCODE_PAGEDOWN,false); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_SPACE,true); assert(mk64_banana_pump_menu()); /* map toggle, persisted */
    key(SDL_SCANCODE_SPACE,false); assert(mk64_banana_pump_menu());
    FILE *settings=fopen(getenv("MK64_TEST_SETTINGS"),"r");
    int map=-1,smooth=-1; assert(settings && fscanf(settings,"%d %d",&map,&smooth)==2); fclose(settings);
    assert(map==(getenv("MK64_SETTINGS_READ")?1:0) && smooth==0);
    if (getenv("MK64_RGDS_STACK")[0]=='1' && !getenv("MK64_SETTINGS_READ")) {
        SDL_Event touch={.type=SDL_FINGERDOWN};
        touch.tfinger.x=.5f; touch.tfinger.y=.1f;
        assert(SDL_PushEvent(&touch)==1 && mk64_banana_pump_menu());
        touch.tfinger.y=.5f+120.f/960.f; /* third Graphics row, lower panel */
        assert(SDL_PushEvent(&touch)==1 && mk64_banana_pump_menu());
        settings=fopen(getenv("MK64_TEST_SETTINGS"),"r");
        int style=-1; assert(settings && fscanf(settings,"%d %d %d",&map,&smooth,&style)==3);
        fclose(settings);
        assert(map==0 && smooth==0 && style==MK64_LAYOUT_CLEAN);
    }
    key(SDL_SCANCODE_BACKSPACE,true);
    assert(!mk64_banana_pump_menu() && resume_calls==1 && !key_state[SDL_SCANCODE_BACKSPACE]);
    key(SDL_SCANCODE_BACKSPACE,false); assert(!mk64_banana_pump_menu());
    assert(!mk64_banana_replaces_map()); /* paused presentation is not a race HUD */
    key(SDL_SCANCODE_F,true); key(SDL_SCANCODE_RETURN,true); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_F,false); key(SDL_SCANCODE_RETURN,false); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_PAGEUP,true); assert(mk64_banana_pump_menu()); /* general */
    key(SDL_SCANCODE_PAGEUP,false); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_DOWN,true); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_DOWN,false); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_SPACE,true); assert(mk64_banana_pump_menu() && !stopped);
    key(SDL_SCANCODE_SPACE,false); assert(mk64_banana_pump_menu());
    key(SDL_SCANCODE_SPACE,true); assert(mk64_banana_pump_menu() && stopped==1);
    assert(!key_state[SDL_SCANCODE_RETURN] && resume_calls==2);
    mk64_banana_shutdown(); SDL_Quit();
    puts("menu: F+START, audio pause/resume, settings, clear keys and double-confirm exit passed");
}
