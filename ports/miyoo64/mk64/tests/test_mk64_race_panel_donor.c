/* Link the actual donor adapter to typed synthetic game globals. No game data. */
#include "mk64_race_panel.h"
#include <assert.h>
#include <stdio.h>
#include <ultra64.h>
#include <common_structs.h>
#include <defines.h>
#include <course.h>
#define gRaceState_AS_U16
#include "main.h"
#include "code_800029B0.h"
#include "code_80057C60.h"
#include "racing/race_logic.h"

static Player players[8];
static u8 pixels_i4[64*64/2];
static Mk64RaceHud snap;

Player *gPlayerOne = players;
hud_player playerHUD[4];
f32 gCourseTimer;
f32 gMiniMapMarkerScale;
s32 gGamestate, gModeSelection, gIsMirrorMode, D_8018D320;
u16 gRaceState, gDemoMode;
s16 gCurrentCourseId, gMiniMapX, gMiniMapY, D_8018D2B0, D_8018D2B8;
s16 D_800E5520[20];
u8 *D_8018D240 = pixels_i4;
s32 gGPCurrentRaceRankByPlayerId[8];

int main(void)
{
    gGamestate = RACING;
    gRaceState = RACE_IN_PROGRESS;
    gModeSelection = GRAND_PRIX;
    gCurrentCourseId = COURSE_CHOCO_MOUNTAIN;
    D_800E5520[COURSE_CHOCO_MOUNTAIN] = sizeof pixels_i4;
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
    pixels_i4[0] = 0x7F;

    assert(mk64_hud_read_donor(&snap));
    assert(snap.racer_count == 2 && snap.racers[0].rank == 3 && snap.racers[0].kind == MK64_HUD_HUMAN);
    assert(snap.racers[0].x == 24 && snap.racers[0].y == 37 && snap.racers[0].on_map);
    assert(snap.finish_y == 24 && snap.time_cs == 2250 && snap.lap == 2 && snap.max_laps == 3);
    assert(snap.outline_i4[0] == 0x7F);

    gIsMirrorMode = 1;
    gMiniMapX = 43; /* game already reflected the marker origin */
    playerHUD[0].lapCount = 3;
    playerHUD[0].someTimer = 7654;
    assert(mk64_hud_read_donor(&snap));
    assert(snap.finished && snap.time_cs == 7654 && snap.mirrored && snap.racers[0].x == 46);
    gModeSelection = TIME_TRIALS;
    players[1].type = PLAYER_EXISTS | PLAYER_INVISIBLE_OR_BOMB;
    assert(mk64_hud_read_donor(&snap));
    assert(snap.racer_count == 2 && snap.racers[1].kind == MK64_HUD_GHOST && snap.racers[0].rank == 0);
    gModeSelection = BATTLE;
    players[1].type = PLAYER_EXISTS | PLAYER_UNKNOWN_0x40;
    assert(mk64_hud_read_donor(&snap));
    assert(!snap.lap && !snap.time_valid && snap.finish_y == -1 && snap.racer_count == 1);

    gCurrentCourseId = COURSE_AWARD_CEREMONY;
    assert(mk64_hud_read_donor(&snap));
    assert(!snap.map_width);
    gDemoMode = 1;
    assert(!mk64_hud_read_donor(&snap) && !snap.active);
    puts("MK64 donor adapter: real ABI, finish time, mirror, ghost, battle and scene filtering passed");
    return 0;
}
