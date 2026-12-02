#ifndef RGDS_SM64_STATUS_H
#define RGDS_SM64_STATUS_H
#include <stdbool.h>
/* A value-only view, published by the game owner once per simulation tick.
 * No game pointers or save mutations cross the platform boundary. */
typedef struct {
    bool valid;
    int course, level, area, act, lives, coins, stars, power;
    unsigned course_stars;
} RgdsSm64Status;
void rgds_sm64_publish_status(const RgdsSm64Status *status);
#endif
