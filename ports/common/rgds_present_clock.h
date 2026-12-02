#ifndef RGDS_PRESENT_CLOCK_H
#define RGDS_PRESENT_CLOCK_H
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t deadline, remainder, frequency;
    unsigned rate;
} RgdsPresentClock;
typedef struct {
    uint64_t start, previous, max_ticks, frequency;
    unsigned intervals;
} RgdsSwapWindow;
typedef struct { double swaps_per_second, max_interval_ms; } RgdsSwapSample;

/* Zero-initialize or reset on pause/suspend. One call per scheduled present,
 * not per simulation tick. Returns nonnegative ticks to wait before swapping.
 * Clock/rate changes and large overruns reanchor instead of accumulating debt. */
uint64_t rgds_present_wait(RgdsPresentClock *clock, uint64_t now,
                           uint64_t frequency, unsigned rate);
/* SM64 keeps fractional deadlines but never tries to catch up more than
 * one presentation period after a stall. Other ports keep their policy. */
void rgds_present_bound_lateness(RgdsPresentClock *clock,uint64_t now,
                                 uint64_t frequency,unsigned rate);
/* Supply completion timestamps for gameplay swaps only. One result per
 * window of at least one second. These are not panel flips or new poses. */
bool rgds_swap_window_record(RgdsSwapWindow *window, uint64_t completed,
                             uint64_t frequency, RgdsSwapSample *sample);

#ifdef __cplusplus
}
#endif
#endif
