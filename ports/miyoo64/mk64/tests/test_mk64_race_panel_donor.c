/* Link the actual donor adapter to typed synthetic game globals. No game data. */
#include "mk64_race_panel.h"
#include <assert.h>
#include <stdio.h>
#include <ultra64.h>
#include <common_structs.h>
#include <defines.h>
#include <course.h>
#include "objects.h"
#include <macros.h>
#include "update_objects.h"
#define gRaceState_AS_U16
#include "main.h"
#include "code_800029B0.h"
#include "code_80057C60.h"
#include "racing/race_logic.h"

static Player players[8];
static u8 pixels_i4[128*64/2];
static Mk64RaceHud snap;

Player *gPlayerOne = players;
hud_player playerHUD[4];
f32 gCourseTimer;
f32 gMiniMapMarkerScale;
s32 gGamestate, gModeSelection, gIsMirrorMode, D_8018D320;
u16 gRaceState, gDemoMode, gIsGamePaused;
s32 gGlobalTimer,gPlayerCountSelection1=1,gIsHUDVisible=1;
s8 gHUDDisable,D_801657D8;
s16 D_8018CF98[4];
static u8 place_i4[4096];
const u8 *mk64_banana_place_art(unsigned rank) { return rank<8?place_i4:NULL; }
Object gObjectList[OBJECT_LIST_SIZE];
s32 gItemWindowObjectByPlayerId[4];
static u8 item_indices[1280];
static u16 item_palette[256], lap_count[3][512];
u8* gItemWindowTextures[16]={item_indices};
u16* gItemWindowTLUTs[16]={item_palette};
u16* gHudLapTextures[3]={lap_count[0],lap_count[1],lap_count[2]};
u16 common_texture_hud_lap[256], common_texture_hud_time[512], common_texture_hud_normal_digit[1664];
s16 gCurrentCourseId, gMiniMapX, gMiniMapY, D_8018D2B0, D_8018D2B8;
s16 D_800E5520[20];
u8 *D_8018D240 = pixels_i4;
s32 gGPCurrentRaceRankByPlayerId[8], gLapCountByPlayerId[8];
/* Synthetic assets with the donor's exact symbol names and dimensions. */
u8 common_texture_portrait_mario[1024]; u16 common_tlut_portrait_mario[256];
u8 common_texture_portrait_luigi[1024]; u16 common_tlut_portrait_luigi[256];
u8 common_texture_portrait_yoshi[1024]; u16 common_tlut_portrait_yoshi[256];
u8 common_texture_portrait_toad[1024]; u16 common_tlut_portrait_toad[256];
u8 common_texture_portrait_donkey_kong[1024]; u16 common_tlut_portrait_donkey_kong[256];
u8 common_texture_portrait_wario[1024]; u16 common_tlut_portrait_wario[256];
u8 common_texture_portrait_peach[1024]; u16 common_tlut_portrait_peach[256];
u8 common_texture_portrait_bowser[1024]; u16 common_tlut_portrait_bowser[256];
u8 common_texture_portrait_question_mark[1024];
u16 common_tlut_portrait_bomb_kart_and_question_mark[256];

int main(void)
{
    gGamestate = RACING;
    gRaceState = RACE_IN_PROGRESS;
    gModeSelection = GRAND_PRIX;
    gCurrentCourseId = COURSE_CHOCO_MOUNTAIN;
    D_800E5520[COURSE_CHOCO_MOUNTAIN] = 64*64/2;
    D_8018D2B0 = D_8018D2B8 = 64;
    D_8018D320 = 3;
    gMiniMapX = 21;
    gMiniMapY = 40;
    gMiniMapMarkerScale = 0.25f;
    gCourseTimer = 22.5f;
    gGPCurrentRaceRankByPlayerId[0] = 2;
    players[0].type = PLAYER_EXISTS | PLAYER_HUMAN;
    players[0].characterId = MARIO;
    players[0].pos[0] = 12;
    players[0].pos[2] = -12;
    players[1].type = PLAYER_EXISTS | PLAYER_CPU;
    players[1].characterId = LUIGI;
    playerHUD[0].lapCount = 1;
    playerHUD[0].unk_81=1;
    place_i4[0]=0xf0;
    pixels_i4[0] = 0x7F;
    ((u8*)common_texture_hud_lap)[1]=1;
    ((u8*)common_texture_hud_time)[1]=1;
    ((u8*)common_texture_hud_normal_digit)[1]=1;
    ((u8*)lap_count[1])[1]=1;
    ((u8*)item_palette)[0]=0xf8; ((u8*)item_palette)[1]=1;
    gObjectList[0].state=2;
    gObjectList[0].activeTexture=item_indices;
    gObjectList[0].activeTLUT=(u8*)item_palette;
    ((u8*)common_tlut_portrait_mario)[0]=0xf8;
    ((u8*)common_tlut_portrait_mario)[1]=0x01; /* opaque red */
    ((u8*)common_tlut_portrait_luigi)[0]=0x07;
    ((u8*)common_tlut_portrait_luigi)[1]=0xc1; /* opaque green */
    ((u8*)common_tlut_portrait_bomb_kart_and_question_mark)[1]=0x01;

    assert(mk64_hud_read_donor(&snap,true));
    assert(snap.racer_count == 2 && snap.racers[0].rank == 3 && snap.racers[0].kind == MK64_HUD_HUMAN);
    assert(snap.racers[0].x == 24 && snap.racers[0].y == 37 && snap.racers[0].on_map);
    assert(snap.finish_y == 24 && snap.time_cs == 2250 && snap.lap == 2 && snap.max_laps == 3);
    assert(snap.outline_i4[0] == 0x7F);
    assert(snap.header_valid && snap.item_valid && snap.item_art[0]==0xffff0000u);
    assert(snap.place_valid && snap.place_art[0]==0xffffb000u && snap.allow_moves);
    assert(mk64_hud_layout_moves(&snap,MK64_LAYOUT_CLEAN)&MK64_HUD_MOVE_PLACE);
    assert(mk64_hud_layout_moves(&snap,MK64_LAYOUT_MK7)&MK64_HUD_REPOS_PLACE);
    assert(mk64_hud_layout_moves(&snap,MK64_LAYOUT_MKDS)&MK64_HUD_REPOS_LAP);
    assert(!(mk64_hud_layout_moves(&snap,MK64_LAYOUT_MKDS2)&MK64_HUD_REPOS_LAP));
    assert(!mk64_hud_layout_moves(&snap,MK64_LAYOUT_CLASSIC));
    gObjectList[0].textureListIndex=16;
    players[0].effects=BANANA_SPINOUT_EFFECT;
    ++gGlobalTimer;
    assert(mk64_hud_read_donor(&snap,true) && !snap.item_valid && snap.racers[0].spin_phase==1);
    assert(mk64_hud_read_donor(&snap,true) && snap.racers[0].spin_phase==1);
    gIsGamePaused=1; ++gGlobalTimer;
    assert(mk64_hud_read_donor(&snap,true) && snap.racers[0].spin_phase==1);
    gIsGamePaused=0; players[0].effects=0;
    for (int i=0;i<14;++i) { ++gGlobalTimer; assert(mk64_hud_read_donor(&snap,true)); }
    assert(!snap.racers[0].spin_phase);
    gObjectList[0].textureListIndex=0;
    assert((snap.portrait_mask & (1u << MARIO)) && snap.portraits[MARIO][0]==0xffff0000u);
    assert((snap.portrait_mask & (1u << LUIGI)) && snap.portraits[LUIGI][0]==0xff00ff00u);
    gCurrentCourseId = COURSE_YOSHI_VALLEY;
    assert(mk64_hud_read_donor(&snap,true));
    assert(snap.racers[0].hidden && (snap.portrait_mask & (1u<<MK64_HUD_QUESTION)));
    gCurrentCourseId = COURSE_CHOCO_MOUNTAIN;

    gIsMirrorMode = 1;
    gMiniMapX = 43; /* game already reflected the marker origin */
    playerHUD[0].lapCount = 3;
    playerHUD[0].someTimer = 7654;
    assert(mk64_hud_read_donor(&snap,true));
    assert(snap.finished && snap.time_cs == 7654 && snap.mirrored && snap.racers[0].x == 46);
    gModeSelection = TIME_TRIALS;
    players[1].type = PLAYER_EXISTS | PLAYER_INVISIBLE_OR_BOMB;
    assert(mk64_hud_read_donor(&snap,true));
    assert(snap.racer_count == 2 && snap.racers[1].kind == MK64_HUD_GHOST && snap.racers[0].rank == 0);
    gModeSelection = BATTLE;
    players[1].type = PLAYER_EXISTS | PLAYER_UNKNOWN_0x40;
    assert(mk64_hud_read_donor(&snap,true));
    assert(!snap.lap && !snap.time_valid && snap.finish_y == -1 && snap.racer_count == 1);

    gCurrentCourseId = COURSE_AWARD_CEREMONY;
    assert(mk64_hud_read_donor(&snap,true));
    assert(!snap.map_width);
    /* Exact stock outline dimensions/capacities from donor src/data/some_data.c.
     * Synthetic pixels only: this verifies all 16 track IDs and four arenas,
     * not course geometry or gameplay. */
    const int stock[20][3]={
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,96,3072},
        {64,64,2048},
        {128,64,4096},
        {64,96,3072},
        {64,64,2048},
        {64,96,3072},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048},
        {64,64,2048}
    };
    unsigned tracks=0;
    for (int i=0;i<20;++i) {
        const bool arena=i==COURSE_BLOCK_FORT || i==COURSE_SKYSCRAPER ||
            i==COURSE_DOUBLE_DECK || i==COURSE_BIG_DONUT;
        gCurrentCourseId=(s16)i;
        gModeSelection=arena?BATTLE:GRAND_PRIX;
        tracks+=!arena;
        D_8018D2B0=stock[i][0]; D_8018D2B8=stock[i][1]; D_800E5520[i]=stock[i][2];
        assert(mk64_hud_read_donor(&snap,false));
        assert(snap.map_width==stock[i][0] && snap.map_height==stock[i][1]);
        assert(!snap.portrait_mask && !snap.header_valid && !snap.item_valid);
        assert(mk64_hud_read_donor(&snap,true) && snap.map_width==stock[i][0]);
        --D_800E5520[i];
        assert(mk64_hud_read_donor(&snap,true) && !snap.map_width);
    }
    assert(tracks==16);
    gDemoMode = 1;
    assert(!mk64_hud_read_donor(&snap,true) && !snap.active);
    puts("MK64 donor adapter: real ABI, finish time, mirror, ghost, battle and scene filtering passed");
    return 0;
}
