#ifndef MK64_RACE_PANEL_H
#define MK64_RACE_PANEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    MK64_HUD_W = 320, MK64_HUD_H = 240,
    MK64_HUD_MAP_MAX = 128,
    MK64_HUD_MAP_BYTES = MK64_HUD_MAP_MAX * MK64_HUD_MAP_MAX / 2,
    MK64_HUD_RACERS = 8,
    MK64_HUD_PORTRAIT_SIZE = 32,
    MK64_HUD_PORTRAIT_PIXELS = 32 * 32,
    MK64_HUD_QUESTION = 8,
    MK64_HUD_PORTRAITS = 9,
};

enum Mk64HudLayout { MK64_LAYOUT_LEGACY, MK64_LAYOUT_CLEAN, MK64_LAYOUT_MK7,
    MK64_LAYOUT_MKDS, MK64_LAYOUT_MKDS2, MK64_LAYOUT_CLASSIC };
enum Mk64HudMove { MK64_HUD_MOVE_MAP=1, MK64_HUD_MOVE_STANDINGS=2,
    MK64_HUD_MOVE_TIME=4, MK64_HUD_MOVE_LAP=8, MK64_HUD_MOVE_ITEM=16,
    MK64_HUD_MOVE_PLACE=32, MK64_HUD_REPOS_PLACE=64, MK64_HUD_REPOS_LAP=128 };

enum Mk64HudMode { MK64_HUD_GP, MK64_HUD_TIME_TRIAL, MK64_HUD_VERSUS, MK64_HUD_BATTLE };
enum Mk64HudRacerKind { MK64_HUD_CPU, MK64_HUD_HUMAN, MK64_HUD_GHOST };

typedef struct {
    float world_x, world_z;
    uint8_t character; /* donor character order, outside 0..7 means unknown */
    uint8_t seat;      /* human controller/slot, 0..3 */
    uint8_t rank;      /* 1..8, 0 means unknown/unranked */
    uint8_t kind;      /* Mk64HudRacerKind */
    bool hidden;       /* original Yoshi Valley rank concealment */
    uint8_t spin_phase; /* 0..14, presentation-only hit rotation */
} Mk64HudRacerInput;

typedef struct {
    bool active, mirrored, time_valid, finished;
    enum Mk64HudMode mode;
    bool allow_moves, timer_movable;
    const uint8_t *outline_i4;
    size_t outline_size;
    int width, height;  /* I4, tightly packed, high nibble first */
    int map_x, map_y;   /* donor's already mirror-adjusted marker origin */
    int finish_y_offset;
    float marker_scale;
    uint32_t time_cs;
    uint8_t lap, max_laps;  /* display lap, 1-based; 0 means unavailable */
    uint8_t racer_count;
    Mk64HudRacerInput racers[MK64_HUD_RACERS];
} Mk64HudInput;

typedef struct {
    int16_t x, y;       /* texture pixel coordinates, not screen coordinates */
    uint8_t character, seat, rank, kind;
    bool on_map, hidden;
    uint8_t spin_phase;
} Mk64HudRacer;

typedef struct {
    bool active, mirrored, time_valid, finished;
    enum Mk64HudMode mode;
    uint16_t map_width, map_height;
    int16_t finish_x, finish_y;
    uint32_t time_cs;
    uint8_t lap, max_laps, racer_count;
    Mk64HudRacer racers[MK64_HUD_RACERS];
    uint8_t outline_i4[MK64_HUD_MAP_BYTES];
    /* Owned decoded CI8 art; validity is per snapshot, never a donor pointer. */
    uint16_t portrait_mask;
    uint32_t portraits[MK64_HUD_PORTRAITS][MK64_HUD_PORTRAIT_PIXELS];
    bool allow_moves, timer_movable;
    bool header_valid, item_valid, place_valid;
    uint32_t place_art[80*40];
    uint32_t lap_art[32*8], lap_count_art[32*16], time_art[32*16];
    uint32_t digits_art[104*16], item_art[40*32];
} Mk64RaceHud;

/* Capture on the game thread. Never retains the outline/source pointer.
 * Inactive input clears the snapshot. Missing/malformed map keeps valid stats. */
bool mk64_hud_capture(Mk64RaceHud *out, const Mk64HudInput *in);

/* Run on the game thread, or hand off an ownership-safe snapshot.
 * Returns false and leaves the destination untouched if inactive/invalid.
 * Output is opaque ARGB8888, stride and capacity in uint32_t pixels. */
bool mk64_hud_draw(const Mk64RaceHud *hud, uint32_t *pixels, size_t stride, size_t capacity);

/* Decode exact bounded texture bytes; output straight ARGB8888. */
bool mk64_hud_decode_rgba16(uint32_t *out, size_t pixels, const uint8_t *src, size_t bytes);
bool mk64_hud_decode_ci8(uint32_t *out, size_t pixels, const uint8_t *src, size_t bytes,
                        const uint8_t *palette, size_t palette_bytes);

/* Decode stock 32x32 CI8 plus a 256-entry big-endian RGBA5551 palette. */
bool mk64_hud_set_portrait(Mk64RaceHud *, unsigned id, const uint8_t *indices,
    size_t index_bytes, const uint8_t *palette, size_t palette_bytes);

/* Opt-in, stock-art split HUD. False leaves destination untouched; caller
 * can fall back to the established dashboard. No game simulation changes. */
bool mk64_hud_draw_native(const Mk64RaceHud *, uint32_t *pixels, size_t stride, size_t capacity);
bool mk64_hud_draw_layout(const Mk64RaceHud *, enum Mk64HudLayout, uint32_t *, size_t stride, size_t capacity);
unsigned mk64_hud_layout_moves(const Mk64RaceHud *, enum Mk64HudLayout);

/* Adapter built only against the pinned Miyoo64 donor with its ARM64 pointer fix. */
bool mk64_hud_read_donor(Mk64RaceHud *out, bool with_art);

#endif
