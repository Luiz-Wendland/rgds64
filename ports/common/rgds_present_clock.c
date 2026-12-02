#include "rgds_present_clock.h"
#include <limits.h>

uint64_t rgds_present_wait(RgdsPresentClock *c, uint64_t now,
                           uint64_t freq, unsigned rate)
{
    if (!rate || freq < rate) {
        *c = (RgdsPresentClock){0};
        return 0;
    }
    if (c->rate != rate || c->frequency != freq ||
        (now > c->deadline && now - c->deadline > freq / 4))
        *c = (RgdsPresentClock){.deadline=now, .frequency=freq, .rate=rate};

    const uint64_t wait = now < c->deadline ? c->deadline - now : 0;
    uint64_t tick = freq / rate;
    c->remainder += freq % rate;
    if (c->remainder >= rate) {
        ++tick;
        c->remainder -= rate;
    }
    if (UINT64_MAX - c->deadline < tick)
        *c = (RgdsPresentClock){0};
    else
        c->deadline += tick;
    return wait;
}

bool rgds_swap_window_record(RgdsSwapWindow *w, uint64_t completed,
                             uint64_t freq, RgdsSwapSample *sample)
{
    if (!freq) {
        *w = (RgdsSwapWindow){0};
        return false;
    }
    if (freq != w->frequency || completed < w->previous) {
        *w = (RgdsSwapWindow){.start=completed, .previous=completed, .frequency=freq};
        return false;
    }
    if (completed == w->previous)
        return false;
    const uint64_t delta = completed - w->previous;
    if (delta > w->max_ticks)
        w->max_ticks = delta;
    w->previous = completed;
    if (w->intervals < UINT_MAX)
        ++w->intervals;
    const uint64_t elapsed = completed - w->start;
    if (elapsed < freq)
        return false;
    *sample = (RgdsSwapSample){.swaps_per_second=(double)w->intervals * freq / elapsed,
                              .max_interval_ms=1000.0 * w->max_ticks / freq};
    *w = (RgdsSwapWindow){.start=completed, .previous=completed, .frequency=freq};
    return true;
}

void rgds_present_bound_lateness(RgdsPresentClock *c,uint64_t now,
                                 uint64_t freq,unsigned rate)
{
    if(!rate||freq<rate)return;
    if(c->rate==rate&&c->frequency==freq&&now>c->deadline&&
        now-c->deadline>=freq/rate)
        *c=(RgdsPresentClock){0};
}
