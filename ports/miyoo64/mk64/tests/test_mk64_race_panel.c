#include "mk64_race_panel.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { STRIDE = MK64_HUD_W + 8 };
static uint32_t fb[STRIDE * MK64_HUD_H + 2];
static Mk64RaceHud hud;

static unsigned count_color(uint32_t c)
{
    unsigned n = 0;
    for (int y = 0; y < MK64_HUD_H; ++y)
        for (int x = 0; x < MK64_HUD_W; ++x)
            n += fb[1 + y * STRIDE + x] == c;
    return n;
}
static uint32_t pixel(int x, int y) { return fb[1 + y * STRIDE + x]; }
static void draw(void)
{
    for (unsigned i = 0; i < sizeof fb / sizeof *fb; ++i)
        fb[i] = 0xdecafbad;
    assert(mk64_hud_draw(&hud, fb+1, STRIDE, STRIDE * MK64_HUD_H));
    for (int y = 0; y < MK64_HUD_H; ++y)
        for (int x = MK64_HUD_W; x < STRIDE; ++x)
            assert(pixel(x,y) == 0xdecafbad);
    assert(fb[0] == 0xdecafbad && fb[STRIDE * MK64_HUD_H + 1] == 0xdecafbad);
    assert(count_color(0xdecafbad) == 0);
}

int main(void)
{
    uint8_t i4[32] = {0};
    i4[0] = 0xF0;
    Mk64HudInput in = {.active=true, .mode=MK64_HUD_GP, .time_valid=true, .time_cs=9345,
        .outline_i4=i4, .outline_size=sizeof i4, .width=8, .height=8,
        .map_x=2, .map_y=2, .marker_scale=.5f, .lap=2, .max_laps=3, .racer_count=6,
        .racers={
            {.world_x=4,.world_z=2,.rank=4,.character=2,.kind=MK64_HUD_CPU},
            {.world_x=4,.world_z=2,.rank=2,.character=0,.kind=MK64_HUD_HUMAN},
            {.world_x=NAN,.world_z=0,.rank=5,.character=1,.kind=MK64_HUD_CPU},
            {.world_x=-1e30f,.world_z=0,.rank=1,.character=4,.kind=MK64_HUD_CPU},
            {.world_x=2,.world_z=-3,.rank=3,.character=3,.kind=MK64_HUD_CPU},
            {.world_x=2,.world_z=4,.rank=19,.character=3,.kind=MK64_HUD_GHOST},
        }};
    assert(mk64_hud_capture(&hud,&in));
    /* Original byte format: transparent black, red, green, blue. */
    const uint8_t colors[]={0,0,0xf8,1,0x07,0xc1,0x00,0x3f};
    uint8_t palette[512]={0}, indexes[1024]={0};
    uint32_t decoded[4]={0};
    memcpy(palette,colors,sizeof colors);
    assert(mk64_hud_decode_rgba16(decoded,4,colors,sizeof colors));
    assert(decoded[0]==0 && decoded[1]==0xffff0000 && decoded[2]==0xff00ff00 && decoded[3]==0xff0000ff);
    assert(!mk64_hud_decode_rgba16(decoded,4,colors,7));
    memset(indexes,1,sizeof indexes);
    for (unsigned id=0;id<MK64_HUD_PORTRAITS;++id)
        assert(mk64_hud_set_portrait(&hud,id,indexes,sizeof indexes,palette,sizeof palette));
    assert(mk64_hud_draw_native(&hud,fb+1,STRIDE,STRIDE*MK64_HUD_H));
    assert(count_color(0xffff0000)>0);
    for (int layout=MK64_LAYOUT_CLEAN;layout<=MK64_LAYOUT_CLASSIC;++layout)
        assert(mk64_hud_draw_layout(&hud,(enum Mk64HudLayout)layout,fb+1,STRIDE,STRIDE*MK64_HUD_H));
    assert(!mk64_hud_draw_layout(&hud,MK64_LAYOUT_LEGACY,fb+1,STRIDE,STRIDE*MK64_HUD_H));
    hud.racers[0].spin_phase=2;
    assert(mk64_hud_draw_native(&hud,fb+1,STRIDE,STRIDE*MK64_HUD_H));
    assert(count_color(0xffff0000)>0);
    assert(!mk64_hud_set_portrait(&hud,4,indexes,1023,palette,sizeof palette));
    assert(!mk64_hud_draw_native(&hud,fb+1,STRIDE,STRIDE*MK64_HUD_H));
    memset(i4,0,sizeof i4);
    assert(hud.outline_i4[0] == 0xF0); /* no donor pointer retained */
    assert(hud.racers[1].on_map && hud.racers[1].x == 4 && hud.racers[1].y == 3);
    assert(!hud.racers[2].on_map && !hud.racers[3].on_map);
    assert(hud.racers[4].y == 1); /* native truncation toward zero */
    assert(!hud.racers[5].rank);
    draw();
    const uint32_t ink = 0xff456280; /* I4=15 at top-left of the image */
    const uint32_t inset = 0xffdbe9e9;
    assert(pixel(150,73) == ink && pixel(278,73) == inset);
    assert(pixel(7,78) == 0xffca3441); /* P1 is displayed at its actual rank (second). */
    assert(pixel(221,133) == 0xffca3441); /* P1 is above overlapping CPU marker. */
    hud.mirrored = true; /* donor coordinates already reflect the mirror, leave them alone */
    draw();
    assert(pixel(150,73) == inset && pixel(278,73) == ink);
    assert(pixel(221,133) == 0xffca3441);

    in.outline_size = 31;
    assert(mk64_hud_capture(&hud,&in));
    assert(!hud.map_width && !hud.racers[1].on_map);
    draw();
    assert(pixel(7,78) == 0xffca3441); /* stats still available without an outline */
    assert(!mk64_hud_draw(&hud, fb, MK64_HUD_W-1, sizeof fb / sizeof *fb));
    assert(!mk64_hud_draw(&hud, fb, STRIDE, STRIDE*MK64_HUD_H-1));

    in.mode = MK64_HUD_BATTLE;
    in.finished = true;
    assert(mk64_hud_capture(&hud,&in));
    assert(!hud.time_valid && !hud.finished && !hud.lap && !hud.max_laps && !hud.racers[1].rank);
    draw();
    in.mode = MK64_HUD_TIME_TRIAL;
    assert(mk64_hud_capture(&hud,&in));
    assert(hud.time_valid && !hud.racers[1].rank);
    draw();
    in.active = false;
    assert(!mk64_hud_capture(&hud,&in));
    assert(!mk64_hud_draw(&hud, fb, STRIDE, sizeof fb / sizeof *fb));
    assert(pixel(0,0) == 0xff263951);
    puts("MK64 race panel: snapshot lifetime, I4/mirror, rank, marker origin, mode policy and bounds passed");
    return 0;
}
