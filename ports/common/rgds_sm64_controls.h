#ifndef RGDS_SM64_CONTROLS_H
#define RGDS_SM64_CONTROLS_H
#include <stdbool.h>
#include <stdint.h>
enum { SM64_PAD_A, SM64_PAD_B, SM64_PAD_X, SM64_PAD_Y, SM64_PAD_L,
    SM64_PAD_R, SM64_PAD_L2, SM64_PAD_R2, SM64_PAD_UP, SM64_PAD_DOWN,
    SM64_PAD_LEFT, SM64_PAD_RIGHT, SM64_PAD_COUNT };
enum { SM64_MAP_NONE, SM64_MAP_A, SM64_MAP_B, SM64_MAP_Z, SM64_MAP_R,
    SM64_MAP_L, SM64_MAP_C_UP, SM64_MAP_C_DOWN, SM64_MAP_C_LEFT,
    SM64_MAP_C_RIGHT, SM64_MAP_COUNT };
enum { SM64_DEADZONE_COUNT=5, SM64_RUMBLE_COUNT=4 };
typedef struct {
    int map[SM64_PAD_COUNT];
    int deadzone, rumble;
} RgdsSm64Controls;
void rgds_sm64_controls_defaults(RgdsSm64Controls *);
bool rgds_sm64_controls_valid(const RgdsSm64Controls *);
bool rgds_sm64_controls_load(RgdsSm64Controls *,const char *path);
bool rgds_sm64_controls_store(const RgdsSm64Controls *,const char *path);
unsigned rgds_sm64_deadzone(const RgdsSm64Controls *);
const RgdsSm64Controls *rgds_sm64_controls_get(void);
uint16_t rgds_sm64_game_blocked(void);
#endif
