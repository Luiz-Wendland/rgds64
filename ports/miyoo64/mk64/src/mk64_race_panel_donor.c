/* Adapter for the pinned Miyoo64 MK64 donor. Builds without asset headers. */
#include "mk64_race_panel.h"
#include <math.h>
#include <string.h>
#include "objects.h"
#include <macros.h>
#include "update_objects.h"
#include <ultra64.h>
#include <common_structs.h>
#include <defines.h>
#include <course.h>

#define gRaceState_AS_U16
#include "main.h"
#include "code_800029B0.h"
#include "code_80057C60.h"
#include "racing/race_logic.h"

extern u16 gRaceState; /* main.c defines this as u16; suppress the historical alternate declaration. */
extern s16 D_800E5520[]; /* capacity reserved for each decoded stock outline */
extern u8 common_texture_portrait_mario[];
extern u16 common_tlut_portrait_mario[];
extern u8 common_texture_portrait_luigi[];
extern u16 common_tlut_portrait_luigi[];
extern u8 common_texture_portrait_yoshi[];
extern u16 common_tlut_portrait_yoshi[];
extern u8 common_texture_portrait_toad[];
extern u16 common_tlut_portrait_toad[];
extern u8 common_texture_portrait_donkey_kong[];
extern u16 common_tlut_portrait_donkey_kong[];
extern u8 common_texture_portrait_wario[];
extern u16 common_tlut_portrait_wario[];
extern u8 common_texture_portrait_peach[];
extern u16 common_tlut_portrait_peach[];
extern u8 common_texture_portrait_bowser[];
extern u16 common_tlut_portrait_bowser[];
extern u8 common_texture_portrait_question_mark[];
extern u16 common_tlut_portrait_bomb_kart_and_question_mark[];
extern s32 gLapCountByPlayerId[];
extern u16 common_texture_hud_lap[], common_texture_hud_time[], common_texture_hud_normal_digit[];
extern const u8 *mk64_banana_place_art(unsigned rank);

/* One cache for fixed ROM-resident art, no heap or per-frame conversion of
 * portraits/digits. A new process has a fresh asset image and cache. */
static Mk64RaceHud art_cache;
static bool base_art_valid;
static uint8_t spin[MK64_HUD_RACERS];
static int last_course=-1;
static uint32_t last_tick;
static bool tick_valid;

static void read_header(Mk64RaceHud *out)
{
    if (!base_art_valid) {
        base_art_valid=mk64_hud_decode_rgba16(art_cache.lap_art,32*8,(const u8*)common_texture_hud_lap,512) &&
            mk64_hud_decode_rgba16(art_cache.time_art,32*16,(const u8*)common_texture_hud_time,1024) &&
            mk64_hud_decode_rgba16(art_cache.digits_art,104*16,(const u8*)common_texture_hud_normal_digit,3328);
    }
    if (!base_art_valid) return;
    memcpy(out->lap_art,art_cache.lap_art,sizeof out->lap_art);
    memcpy(out->time_art,art_cache.time_art,sizeof out->time_art);
    memcpy(out->digits_art,art_cache.digits_art,sizeof out->digits_art);
    const unsigned lap=out->lap>=1 && out->lap<=3 ? out->lap-1 : 0;
    out->header_valid=mk64_hud_decode_rgba16(out->lap_count_art,32*16,(const u8*)gHudLapTextures[lap],1024);
}

static void read_item(Mk64RaceHud *out)
{
    const int index=gItemWindowObjectByPlayerId[0];
    if (index<0 || index>=OBJECT_LIST_SIZE) return;
    const Object *obj=&gObjectList[index];
    if (obj->state<2) return;
    /* Never dereference arbitrary object pointers: accept only an exact pair
     * from the game's 16 stock texture/palette entries (including roulette). */
    const int frame=obj->textureListIndex;
    if (frame<0 || frame>=16 || obj->activeTexture!=gItemWindowTextures[frame] ||
        obj->activeTLUT!=(const u8*)gItemWindowTLUTs[frame]) return;
    out->item_valid=mk64_hud_decode_ci8(out->item_art,40*32,obj->activeTexture,1280,
                                    obj->activeTLUT,512);
}

static void read_place(Mk64RaceHud *out)
{
    if (out->mode==MK64_HUD_TIME_TRIAL || out->mode==MK64_HUD_BATTLE || !playerHUD[0].unk_81) return;
    const int rank=D_8018CF98[0];
    if (rank<0 || rank>=8) return;
    const u8 *art=mk64_banana_place_art((unsigned)rank);
    if (!art) return;
    bool visible=false;
    /* Stock I4 place texture, 128x64; downsample to the final 80x40 box.
     * Alpha blending keeps the original silhouette rather than a text label. */
    for (unsigned y=0;y<40;++y) for (unsigned x=0;x<80;++x) {
        const unsigned sx=x*128/80,sy=y*64/40;
        const unsigned pair=art[sy*64+sx/2];
        const unsigned a=(sx&1?pair&15:pair>>4)*17;
        out->place_art[y*80+x]=(a<<24)|0x00ffb000u;
        visible|=a!=0;
    }
    out->place_valid=visible;
}

static void reset_motion(void)
{
    memset(spin,0,sizeof spin);
    tick_valid=false;
    last_course=-1;
}

static void update_motion(int course)
{
    const uint32_t tick=(uint32_t)gGlobalTimer;
    if (course!=last_course || gRaceState==RACE_STAGING) {
        reset_motion();
        last_course=course;
    }
    if (gIsGamePaused || (tick_valid && tick==last_tick)) return;
    last_tick=tick; tick_valid=true;
    for (unsigned i=0;i<MK64_HUD_RACERS;++i) {
        const Player *p=gPlayerOne+i;
        if (!(p->type & PLAYER_EXISTS)) { spin[i]=0; continue; }
        const bool hit=(p->effects & (DRIVING_SPINOUT_EFFECT|BANANA_SPINOUT_EFFECT|
            HIT_BY_GREEN_SHELL_EFFECT|HIT_BY_STAR_EFFECT|EXPLOSION_CRASH_EFFECT|
            LIGHTNING_STRIKE_EFFECT|TERRAIN_TUMBLE_EFFECT|SQUISH_EFFECT))!=0;
        if (hit || spin[i]) spin[i]=(uint8_t)((spin[i]+1)%15);
    }
}

static bool read_portrait(Mk64RaceHud *out,unsigned id)
{
    static const u8 *const image[]={common_texture_portrait_mario,common_texture_portrait_luigi,common_texture_portrait_yoshi,common_texture_portrait_toad,common_texture_portrait_donkey_kong,common_texture_portrait_wario,common_texture_portrait_peach,common_texture_portrait_bowser,common_texture_portrait_question_mark};
    static const u16 *const palette[]={common_tlut_portrait_mario,common_tlut_portrait_luigi,common_tlut_portrait_yoshi,common_tlut_portrait_toad,common_tlut_portrait_donkey_kong,common_tlut_portrait_wario,common_tlut_portrait_peach,common_tlut_portrait_bowser,common_tlut_portrait_bomb_kart_and_question_mark};
    if (id >= MK64_HUD_PORTRAITS) return false;
    if (out->portrait_mask & (1u<<id)) return true;
    /* These are fixed-size stock symbols from yamls/us/common_data.yml.
     * They are already resident after the private asset loader succeeds. */
    if (!(art_cache.portrait_mask & (1u<<id)) &&
        !mk64_hud_set_portrait(&art_cache,id,image[id],1024,(const u8 *)palette[id],512)) return false;
    memcpy(out->portraits[id],art_cache.portraits[id],sizeof out->portraits[id]);
    out->portrait_mask |= (uint16_t)(1u<<id);
    return true;
}


bool mk64_hud_read_donor(Mk64RaceHud *out,bool with_art)
{
    const int course = gCurrentCourseId;
    if (gGamestate != RACING || gDemoMode || !gPlayerOne ||
        gRaceState < RACE_STAGING || gRaceState > RACE_DONE) {
        reset_motion();
        return mk64_hud_capture(out, NULL);
    }
    if (with_art) update_motion(course);
    else reset_motion();

    Mk64HudInput in = {.active=true, .mirrored=gIsMirrorMode != 0,
        .width=D_8018D2B0, .height=D_8018D2B8,
        .map_x=gMiniMapX, .map_y=gMiniMapY,
        .marker_scale=gMiniMapMarkerScale,
        .allow_moves=gPlayerCountSelection1==1 && !gIsGamePaused && !gHUDDisable &&
            gIsHUDVisible && !D_801657D8 && gRaceState==RACE_IN_PROGRESS,
        .timer_movable=playerHUD[0].blinkTimer==0};
    switch (gModeSelection) {
    case GRAND_PRIX: in.mode = MK64_HUD_GP; break;
    case TIME_TRIALS: in.mode = MK64_HUD_TIME_TRIAL; break;
    case VERSUS: in.mode = MK64_HUD_VERSUS; break;
    case BATTLE: in.mode = MK64_HUD_BATTLE; break;
    default: return mk64_hud_capture(out, NULL);
    }
    /* The compiled stock outline-size table has exactly 20 entries; Rainbow
     * Road, arenas, etc. are in the same table. Unknown/custom tracks must
     * not read the previous track's pointer or a guessed texture size. */
    if (course >= 0 && course < 20 && D_800E5520[course] > 0) {
        in.outline_i4 = D_8018D240; /* native pointer in the ARM64 donor patch */
        in.outline_size = (size_t)D_800E5520[course];
        switch (course) {
        case COURSE_MARIO_RACEWAY: in.finish_y_offset = -2; break;
        case COURSE_CHOCO_MOUNTAIN: in.finish_y_offset = -16; break;
        case COURSE_KALAMARI_DESERT: in.finish_y_offset = 4; break;
        }
        if (in.mode == MK64_HUD_BATTLE)
            in.finish_y_offset = INT16_MIN; /* there is no finish line on an arena */
    }
    if (in.mode != MK64_HUD_BATTLE && (gPlayerOne[0].type & PLAYER_EXISTS)) {
        const int lap = playerHUD[0].lapCount;
        const int max_laps = D_8018D320;
        if (max_laps >= 1 && max_laps <= 9 && lap >= 0) {
            in.max_laps = (uint8_t)max_laps;
            in.lap = (uint8_t)(lap < max_laps ? lap + 1 : max_laps);
            in.finished = playerHUD[0].raceCompleteBool != 0 || lap >= max_laps;
        }
        if (in.finished) {
            in.time_cs = playerHUD[0].someTimer; /* same final time as the original HUD */
            in.time_valid = true;
        } else if (gRaceState >= RACE_IN_PROGRESS && isfinite(gCourseTimer) &&
                   gCourseTimer >= 0 && gCourseTimer < 6000.0f) {
            in.time_cs = (uint32_t)(gCourseTimer * 100.0f);
            in.time_valid = true;
        }
    }
    for (unsigned i = 0; i < MK64_HUD_RACERS; ++i) {
        const Player *p = gPlayerOne + i;
        const unsigned type = p->type;
        if (!(type & PLAYER_EXISTS))
            continue;
        const bool ghost = in.mode == MK64_HUD_TIME_TRIAL && i &&
            (type & PLAYER_INVISIBLE_OR_BOMB);
        if ((in.mode == MK64_HUD_TIME_TRIAL && i && !ghost) ||
            (in.mode == MK64_HUD_BATTLE && (type & PLAYER_UNKNOWN_0x40)))
            continue;
        const int rank = gGPCurrentRaceRankByPlayerId[i];
        in.racers[in.racer_count++] = (Mk64HudRacerInput){
            .world_x=p->pos[0], .world_z=p->pos[2], .character=(uint8_t)p->characterId, .seat=(uint8_t)i,
            .rank=rank >= 0 && rank < MK64_HUD_RACERS ? (uint8_t)(rank + 1) : 0,
            .kind=ghost ? MK64_HUD_GHOST : (type & PLAYER_HUMAN) ? MK64_HUD_HUMAN : MK64_HUD_CPU,
            .hidden=course==COURSE_YOSHI_VALLEY && !in.finished && gLapCountByPlayerId[i]<3,
            .spin_phase=spin[i],
        };
    }
    if (!mk64_hud_capture(out,&in)) return false;
    if (!with_art) return true;
    if (in.mode != MK64_HUD_BATTLE) {
        read_header(out);
        read_item(out);
        read_place(out);
    }
    if (in.mode == MK64_HUD_GP || in.mode == MK64_HUD_VERSUS)
        for (unsigned i=0;i<out->racer_count;++i) {
            const Mk64HudRacer *r=&out->racers[i];
            if (r->rank && r->rank<=4)
                (void)read_portrait(out,r->hidden ? MK64_HUD_QUESTION : r->character);
        }
    return true;
}
